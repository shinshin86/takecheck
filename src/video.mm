#include "take.hpp"
#include "motion.hpp"
#include "regions.hpp"
#include "colour.hpp"
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <Accelerate/Accelerate.h>
#import <CoreText/CoreText.h>
#import <Metal/Metal.h>
#include "tracking.hpp"
#include "transition.hpp"
#import <Vision/Vision.h>
#import <CoreML/CoreML.h>
#include <dispatch/dispatch.h>
#include <future>
#include <deque>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <libproc.h>
#include <sys/resource.h>

static string str(NSString *s) {
    return s ? string(s.UTF8String) : "";
}
static NSString *ns(Path p) {
    return [NSString stringWithUTF8String:p.c_str()];
}
template <typename T> struct CFRef {
    T v = nullptr;
    CFRef(T p = nullptr) : v(p) {}
    ~CFRef() {
        if (v)
            CFRelease(v);
    }
    CFRef(const CFRef &) = delete;
    operator T() const { return v; }
};
static id<MTLDevice> device() {
    static id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    return d;
}
int memoryPressure() {
    int level = 0;
    size_t len = sizeof level;
    if (sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &len, nullptr, 0))
        return 0;
    return level;
}
J resources() {
    struct rusage_info_v4 r = {};
    J j;
    if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&r) == 0) {
        j["footprint_bytes"] = r.ri_phys_footprint;
        j["peak_footprint_bytes"] = r.ri_lifetime_max_phys_footprint;
    }
    struct xsw_usage sw;
    size_t n = sizeof sw;
    j["swap_bytes"] = sysctlbyname("vm.swapusage", &sw, &n, nullptr, 0) == 0 ? J(sw.xsu_used) : J(nullptr);
    int pressure = 0;
    n = sizeof pressure;
    j["pressure"] = sysctlbyname("kern.memorystatus_vm_pressure_level", &pressure, &n, nullptr, 0) == 0
                        ? J(pressure)
                        : J(nullptr);
    j["metal_allocated_bytes"] = device() ? J(device().currentAllocatedSize) : J(nullptr);
    return j;
}
J systemInfo() {
    @autoreleasepool {
        char brand[128] = {};
        size_t n = sizeof brand;
        sysctlbyname("machdep.cpu.brand_string", brand, &n, nullptr, 0);
        auto proc = NSProcessInfo.processInfo;
        return {{"os", str(proc.operatingSystemVersionString)},
                {"arch", "arm64"},
                {"chip", brand},
                {"memory_bytes", proc.physicalMemory},
                {"free_bytes", fs::space(".").available},
                {"metal", str(device().name)},
                {"frame_extraction_available", true},
                {"build_id", "0.1.0"},
                {"resources", resources()}};
    }
}
static void requireDecode(bool ok) {
    if (!ok)
        fail(3, "decode", "映像を復号できません", "破損のないH.264またはHEVC SDRを指定してください");
}
static bool flagged(CMSampleBufferRef s, CFStringRef key) {
    auto a = CMSampleBufferGetSampleAttachmentsArray(s, false);
    if (!a || !CFArrayGetCount(a))
        return false;
    return CFDictionaryGetValue((CFDictionaryRef)CFArrayGetValueAtIndex(a, 0), key) == kCFBooleanTrue;
}
struct Movie::Impl {
    AVURLAsset *asset;
    AVAssetTrack *track;
    CGAffineTransform matrix;
    CGSize natural;
    int width, height;
    using Sample = function<bool(CMSampleBufferRef, int, CMTime, CMTime, bool)>;
    void read(CMTime start, Sample visit) {
        @autoreleasepool {
            NSError *err = nil;
            auto reader = [[AVAssetReader alloc] initWithAsset:asset error:&err];
            requireDecode(reader != nil);
            auto out = [[AVAssetReaderTrackOutput alloc] initWithTrack:track outputSettings:nil];
            out.alwaysCopiesSampleData = NO;
            if (CMTIME_IS_NUMERIC(start))
                reader.timeRange = CMTimeRangeMake(start, kCMTimePositiveInfinity);
            requireDecode([reader canAddOutput:out]);
            [reader addOutput:out];
            requireDecode([reader startReading]);
            int ordinal = 0;
            while (true) {
                @autoreleasepool {
                    checkpoint();
                    CFRef<CMSampleBufferRef> s([out copyNextSampleBuffer]);
                    if (!s.v)
                        break;
                    if (!CMSampleBufferGetNumSamples(s))
                        continue;
                    requireDecode(CMSampleBufferGetNumSamples(s) == 1);
                    CMTime pts = CMSampleBufferGetOutputPresentationTimeStamp(s);
                    CMTime dur = CMSampleBufferGetOutputDuration(s);
                    bool visible = !flagged(s, kCMSampleAttachmentKey_DoNotDisplay) &&
                                   CMTIME_IS_NUMERIC(pts) && CMTimeCompare(pts, track.timeRange.start) >= 0 &&
                                   CMTimeCompare(pts, CMTimeRangeGetEnd(track.timeRange)) < 0;
                    if (!visit(s, ordinal++, pts, dur, visible)) {
                        [reader cancelReading];
                        return;
                    }
                }
            }
            requireDecode(reader.status == AVAssetReaderStatusCompleted);
        }
    }
};
Movie::Movie(const Path &p) : impl(make_shared<Impl>()) {
    @autoreleasepool {
        auto &m = *impl;
        m.asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:ns(p)]
                                      options:@{
                                          AVURLAssetPreferPreciseDurationAndTimingKey : @YES
                                      }];
        if (m.asset.hasProtectedContent)
            fail(3, "protected", "DRM保護には対応していません");
        auto videos = [m.asset tracksWithMediaType:AVMediaTypeVideo];
        auto audio = [m.asset tracksWithMediaType:AVMediaTypeAudio].count > 0;
        for (AVAssetTrack *v in videos)
            if (v.enabled && v.formatDescriptions.count) {
                m.track = v;
                break;
            }
        if (!m.track) {
            if (audio)
                fail(3, "no_video", "映像トラックがありません");
            fail(3, "corrupt", "映像トラックを開けません");
        }
        auto desc = (__bridge CMFormatDescriptionRef)m.track.formatDescriptions.firstObject;
        auto codec = CMFormatDescriptionGetMediaSubType(desc);
        if ([m.track hasMediaCharacteristic:AVMediaCharacteristicContainsHDRVideo] || codec == 'dvh1' ||
            codec == 'dvhe')
            fail(3, "unsupported_hdr", "HDRには対応していません", "SDR版を指定してください");
        for (id d in m.track.formatDescriptions) {
            auto tr = (__bridge NSString *)CMFormatDescriptionGetExtension(
                (__bridge CMFormatDescriptionRef)d, kCMFormatDescriptionExtension_TransferFunction);
            if ([tr containsString:@"2084"] || [tr containsString:@"HLG"])
                fail(3, "unsupported_hdr", "HDRには対応していません");
        }
        if (codec != 'avc1' && codec != 'avc3' && codec != 'hvc1' && codec != 'hev1')
            fail(3, "unsupported_codec", "H.264/HEVCを指定してください");
        m.natural = CMVideoFormatDescriptionGetPresentationDimensions(desc, true, true);
        auto tr = m.track.preferredTransform;
        auto rect = CGRectApplyAffineTransform({CGPointZero, m.natural}, tr);
        tr.tx -= rect.origin.x;
        tr.ty -= rect.origin.y;
        m.matrix = tr;
        m.width = lround(rect.size.width);
        m.height = lround(rect.size.height);
        requireDecode(m.width > 0 && m.height > 0 && m.width <= 16384 && m.height <= 16384);
        auto duration = CMTimeGetSeconds(m.track.timeRange.duration);
        if (!isfinite(duration) || duration <= 0)
            fail(3, "zero_frames", "有効な映像がありません");
        info = {{"source", p.string()},
                {"width", m.width},
                {"height", m.height},
                {"rotation", (360 + int(round(atan2(tr.b, tr.a) * 180 / M_PI))) % 360},
                {"codec", codec == 'avc1' || codec == 'avc3' ? "H.264" : "HEVC"},
                {"duration_s", duration},
                {"nominal_fps", m.track.nominalFrameRate},
                {"audio", audio},
                {"frame_count", nullptr},
                {"hardware_supported", bool(VTIsHardwareDecodeSupported(codec))}};
    }
}
struct Decoder {
    CFRef<VTDecompressionSessionRef> session;
    string path;
    void start(CMSampleBufferRef sample) {
        if (session.v)
            return;
        NSDictionary *spec =
            @{(__bridge NSString *)kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder : @YES};
        NSDictionary *attrs = @{
            (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
            (id)kCVPixelBufferIOSurfacePropertiesKey : @{}
        };
        requireDecode(!VTDecompressionSessionCreate(nullptr, CMSampleBufferGetFormatDescription(sample),
                                                    (__bridge CFDictionaryRef)spec,
                                                    (__bridge CFDictionaryRef)attrs, nullptr, &session.v));
        CFRef<CFTypeRef> hw;
        VTSessionCopyProperty(session, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder,
                              nullptr, &hw.v);
        path = hw.v == kCFBooleanTrue ? "hardware" : hw.v == kCFBooleanFalse ? "software" : "unreported";
    }
    void decode(CMSampleBufferRef sample, bool need, const function<void(CVPixelBufferRef)> &use) {
        start(sample);
        __block CVPixelBufferRef image = nullptr;
        if (!need) {
            requireDecode(!VTDecompressionSessionDecodeFrameWithOutputHandler(
                session, sample,
                kVTDecodeFrame_DoNotOutputFrame | kVTDecodeFrame_EnableAsynchronousDecompression, nullptr,
                ^(OSStatus, VTDecodeInfoFlags, CVImageBufferRef, CMTime, CMTime){
                }));
            return;
        }
        auto status = VTDecompressionSessionDecodeFrameWithOutputHandler(
            session, sample, 0, nullptr,
            ^(OSStatus err, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime, CMTime) {
              if (!err && !(flags & kVTDecodeInfo_FrameDropped) && img)
                  image = CVPixelBufferRetain(img);
            });
        CFRef<CVPixelBufferRef> result(image);
        requireDecode(!status && (!need || image));
        if (need)
            use(image);
    }
};
static CGContextRef context(Image &i) {
    CFRef<CGColorSpaceRef> cs(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    auto c = CGBitmapContextCreate(i.pixels.data(), i.w, i.h, 8, i.w * 4, cs,
                                   uint32_t(kCGImageAlphaNoneSkipLast) | kCGBitmapByteOrder32Big);
    if (!c)
        fail(5, "memory", "画像バッファを確保できません");
    return c;
}
// Core Graphics lazily initializes its NV12 drawing path. Use a tiny
// neutral surface to overlap that cost with opening the hardware decoder.
static void prepareDrawing() {
    @autoreleasepool {
        CFRef<CVPixelBufferRef> pb;
        auto fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        if (CVPixelBufferCreate(nullptr, 64, 64, fmt, nullptr, &pb.v) ||
            CVPixelBufferLockBaseAddress(pb, 0))
            return;
        for (int i = 0; i < 2; i++)
            memset(CVPixelBufferGetBaseAddressOfPlane(pb, i), 128,
                   CVPixelBufferGetHeightOfPlane(pb, i) * CVPixelBufferGetBytesPerRowOfPlane(pb, i));
        CVPixelBufferUnlockBaseAddress(pb, 0);
        CFRef<CGImageRef> src;
        if (VTCreateCGImageFromCVPixelBuffer(pb, nullptr, &src.v))
            return;
        Image image(64, 64);
        CFRef<CGContextRef> c(context(image));
        CGContextDrawImage(c, CGRectMake(0, 0, 64, 64), src);
    }
}
static Image convert(CVPixelBufferRef pb, Movie::Impl &m, int edge) {
    double scale = edge ? min(1., double(edge) / max(m.width, m.height)) : 1.;
    Image img(max(1, int(round(m.width * scale))), max(1, int(round(m.height * scale))));
    CFRef<CGImageRef> source;
    requireDecode(!VTCreateCGImageFromCVPixelBuffer(pb, nullptr, &source.v));
    CFRef<CGContextRef> c(context(img));
    CGContextTranslateCTM(c, 0, img.h);
    CGContextScaleCTM(c, double(img.w) / m.width, -double(img.h) / m.height);
    CGContextConcatCTM(c, m.matrix);
    CGContextTranslateCTM(c, 0, m.natural.height);
    CGContextScaleCTM(c, 1, -1);
    CGContextSetInterpolationQuality(c, kCGInterpolationLow);
    CGContextDrawImage(c, {CGPointZero, m.natural}, source);
    return img;
}
Image scaled(const Image &img, int edge) {
    double ratio = min(1., double(edge) / max(img.w, img.h));
    Image out(max(1, int(lround(img.w * ratio))), max(1, int(lround(img.h * ratio))));
    vImage_Buffer src{const_cast<uint8_t *>(img.pixels.data()), size_t(img.h), size_t(img.w), size_t(img.w) * 4};
    vImage_Buffer dst{out.pixels.data(), size_t(out.h), size_t(out.w), size_t(out.w) * 4};
    requireDecode(!vImageScale_ARGB8888(&src, &dst, nullptr, kvImageDoNotTile));
    return out;
}
struct Thumb {
    static constexpr int W = regions::width, H = regions::height;
    regions::Plane y;
    array<int, 48> hist{};
    string field;
    double mean = 0, sharp = 0;
    Thumb(CVPixelBufferRef pb) {
        requireDecode(!CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly));
        auto plane = [&](int i) {
            return vImage_Buffer{CVPixelBufferGetBaseAddressOfPlane(pb, i),
                                 CVPixelBufferGetHeightOfPlane(pb, i), CVPixelBufferGetWidthOfPlane(pb, i),
                                 CVPixelBufferGetBytesPerRowOfPlane(pb, i)};
        };
        auto l = plane(0), uv = plane(1);
        vImage_Buffer t = {y.data(), H, W, W};
        auto err = vImageScale_Planar8(&l, &t, nullptr, kvImageDoNotTile);
        array<int, 6> hues{};
        if (err) {
            CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
            requireDecode(false);
        }
        for (size_t r = 0; r < H; r++) {
            auto p = (uint8_t *)uv.data + uv.rowBytes * (r * uv.height / H);
            for (int x = 0; x < W; x++) {
                auto a = p + 2 * (x * uv.width / W);
                int bin = colour::classify(y[r * W + x], a[0], a[1]);
                if (bin >= 0)
                    hues[bin]++;
                hist[16 + a[0] / 16]++;
                hist[32 + a[1] / 16]++;
            }
        }
        CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
        for (int k = 0; k < W * H; k++) {
            mean += y[k];
            hist[y[k] / 16]++;
            if (k >= W && k % W)
                sharp += abs(y[k] - y[k - 1]) + abs(y[k] - y[k - W]);
        }
        for (size_t k = 0; k < hues.size(); k++)
            if (hues[k] >= W * H * .80)
                field = colour::names[k];
        mean /= W * H * 255.;
        sharp /= W * H * 510.;
    }
    J compare(const Thumb &prev) const {
        double diff = 0, h = 0;
        for (size_t i = 0; i < y.size(); i++)
            diff += abs(y[i] - prev.y[i]);
        for (size_t i = 0; i < hist.size(); i++)
            h += abs(hist[i] - prev.hist[i]);
        return {{"luma_diff", diff / (W * H * 255.)},
                {"color_diff", h / (W * H * 6.)},
                {"exposure_delta", mean - prev.mean},
                {"field_colour", field},
                {"sharpness", sharp}};
    }
};
static CMTime pts(const Stamp &s) {
    return CMTimeMake(s.pts, s.scale);
}
// Dispatch synchronously so pixel buffers and frame metadata remain owned
// by the reader. Propagate exceptions only after all jobs have finished.
template <class F> static void parallelFrames(int count, F work) {
    if (count <= 1) {
        if (count)
            work(0);
        return;
    }
    vector<exception_ptr> errors(count);
    auto failures = errors.data();
    dispatch_apply(count, DISPATCH_APPLY_AUTO, ^(size_t i) {
        try {
            work(i);
        } catch (...) {
            failures[i] = current_exception();
        }
    });
    for (auto &error : errors)
        if (error)
            rethrow_exception(error);
}
Index Movie::scan(bool motion, map<int, Image> *cells, tracking::Stream *stream) {
    Index x;
    int sync = 0;
    Decoder dec;

    impl->read(kCMTimeInvalid, [&](auto s, int n, CMTime p, CMTime d, bool visible) {
        if (!flagged(s, kCMSampleAttachmentKey_NotSync))
            sync = n;
        if (visible)
            x.frames.push_back({p.value, p.timescale, d.value, d.timescale, n, sync});

        return true;
    });
    if (!x.size())
        fail(3, "zero_frames", "表示可能なコマがありません");
    x.decoder = dec.path.empty() ? "index_only" : dec.path;
    stable_sort(x.frames.begin(), x.frames.end(),
                [](auto &a, auto &b) { return CMTimeCompare(pts(a), pts(b)) < 0; });
    for (int i = 0; i < x.size(); i++) {
        auto &s = x.frames[i];
        auto end = CMTimeRangeGetEnd(impl->track.timeRange);
        if (i + 1 < x.size() && CMTimeCompare(pts(x.frames[i + 1]), pts(s)) > 0)
            end = pts(x.frames[i + 1]);
        auto d = CMTimeSubtract(end, pts(s));
        if (s.dscale <= 0 || s.duration <= 0 || CMTimeCompare(CMTimeMake(s.duration, s.dscale), d) > 0) {
            s.duration = d.value;
            s.dscale = d.timescale;
        }
    }
    if (motion) {
        if (stream)
            stream->begin(x);
        // The compressed index establishes B-frame order. Bound the asynchronous
        // decoder and CPU work to one batch each. Only thumbnails survive reordering.
        if (cells)
            for (auto [n, _] : select(x, 0, x.size() - 1, 12, false))
                cells->try_emplace(n);
        map<int, int> byDecode;
        for (int i = 0; i < x.size(); i++)
            byDecode[x.frames[i].decode] = i;
        map<int, Thumb> pending;
        regions::Tracker tracker;
        struct Output {
            CFRef<CVPixelBufferRef> buffer;
            optional<Thumb> thumb;
            optional<Image> view;
            int number = -1;
        };
        constexpr int capacity = 6;
        struct Group {
            array<Output, capacity> frames;
            dispatch_group_t ready = dispatch_group_create();
        };
        auto slots = make_shared<Group>();
        int depth = memoryPressure() == 1 && int64_t(impl->width) * impl->height <= 2304000 ? capacity : 3;
        x.motion.resize(x.size());
        int used = 0, next = 0;
        future<void> processing;
        auto drain = [&]() {
            if (!used)
                return;
            // Join the preceding group before mutating the presentation-order map.
            // Keep the next hardware decode in flight during CPU feature extraction.
            if (processing.valid())
                processing.get();
            processing = async(launch::async, [&, group = std::move(slots), count = used] {
                // Let the reader queue another group while this one decodes.
                // The callback owns its group even on cancellation or timeout.
                requireDecode(!dispatch_group_wait(group->ready, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
                parallelFrames(count, [&](int k) {
                    auto &slot = group->frames[k];
                    requireDecode(slot.buffer.v);
                    slot.thumb.emplace(slot.buffer.v);
                    if (stream && stream->ids.contains(slot.number)) {
                        @autoreleasepool {
                            slot.view = convert(slot.buffer.v, *impl, 640);
                        }
                    }
                    if (cells && cells->contains(slot.number)) {
                        @autoreleasepool {
                            cells->at(slot.number) = convert(slot.buffer.v, *impl, 384);
                        }
                    }
                    CFRelease(slot.buffer.v);
                    slot.buffer.v = nullptr;
                });
                for (int k = 0; k < count; k++) {
                    auto &slot = group->frames[k];
                    pending.emplace(slot.number, std::move(*slot.thumb));
                    if (slot.view)
                        stream->push(slot.number, std::move(*slot.view));
                }
                int begin = next;
                while (pending.contains(next))
                    ++next;
                const auto &ready = pending;
                parallelFrames(next - begin, [&](int offset) {
                    int i = begin + offset;
                    auto &cur = ready.at(i);
                    auto &prev = ready.at(max(0, i - 1));
                    auto m = cur.compare(prev);
                    m.update(motion::estimate(prev.y.data(), cur.y.data(), Thumb::W, Thumb::H));
                    if (i == 0)
                        m["reason"] = "first_frame";
                    m.update(x.ref(i));
                    x.motion[i] = std::move(m);
                });
                {
                    Timer timer;
                    for (int n = begin; n < next; ++n)
                        tracker.push(x, n, ready.at(n).y);
                    x.regionMs += timer.ms();
                }
                pending.erase(pending.begin(), pending.lower_bound(next - 1));
            });
            slots = make_shared<Group>();
            used = 0;
        };
        try {
            impl->read(kCMTimeInvalid, [&](auto sample, int n, CMTime p, CMTime, bool visible) {
                if (!visible) {
                    dec.decode(sample, false, [](auto) {});
                    return true;
                }
                requireDecode(byDecode.contains(n) && CMTimeCompare(p, pts(x.frames[byDecode[n]])) == 0);
                dec.start(sample);
                auto group = slots;
                int k = used++;
                group->frames[k].number = byDecode[n];
                dispatch_group_enter(group->ready);
                auto status = VTDecompressionSessionDecodeFrameWithOutputHandler(
                    dec.session, sample, kVTDecodeFrame_EnableAsynchronousDecompression, nullptr,
                    ^(OSStatus err, VTDecodeInfoFlags flags, CVImageBufferRef img, CMTime, CMTime) {
                      if (!err && !(flags & kVTDecodeInfo_FrameDropped) && img)
                          group->frames[k].buffer.v = CVPixelBufferRetain(img);
                      dispatch_group_leave(group->ready);
                    });
                requireDecode(!status);
                if (used == depth)
                    drain();
                return true;
            });
            requireDecode(!VTDecompressionSessionWaitForAsynchronousFrames(dec.session));
            drain();
            if (processing.valid())
                processing.get();
            requireDecode(next == x.size());
            {
                const auto &m = *impl;
                const auto &t = m.matrix;
                Timer timer;
                auto w = m.natural.width, h = m.natural.height;
                x.regions = tracker.finish(x, {{t.a * w / m.width, t.b * w / m.height},
                                               {t.c * h / m.width, t.d * h / m.height},
                                               {t.tx / m.width, t.ty / m.height}});
                x.regionMs += timer.ms();
            }
            x.decoder = dec.path;
        } catch (...) {
            if (dec.session.v)
                VTDecompressionSessionWaitForAsynchronousFrames(dec.session);
            throw;
        }
    }
    return x;
}
void Movie::extract(const Index &x, set<int> wanted, int edge, Handler use, OutputOrder output) {
    if (wanted.empty())
        return;
    static once_flag once;
    future<void> warm;
    call_once(once, [&] { warm = async(launch::async, prepareDrawing); });
    // Only dispatch independent writes. Bound the number of retained surfaces
    // and full-sized RGB/PNG buffers, especially for 4K or memory pressure.
    size_t depth = 1;
    if (wanted.size() > 1 && output == OutputOrder::Independent) {
        int pressure = memoryPressure();
        if (pressure < 4) {
            // At normal pressure, allow two UHD PNGs or three thumbnails.
            // Halve the pixel budget when pressure is elevated or unknown.
            constexpr size_t pixelBlock = 8 * 1024 * 1024;
            size_t budget = (edge ? 3 : 2) * pixelBlock;
            if (pressure != 1)
                budget /= 2;
            depth = clamp<size_t>(budget / (size_t(impl->width) * impl->height), 1, 4);
        }
    }
    map<int, int> order;
    int start = INT_MAX;
    for (int i : wanted)
        start = min(start, x.frames.at(i).sync);
    for (int i = 0; i < x.size(); i++)
        order.emplace(x.frames[i].decode, i);
    auto attempt = [&](int base) -> bool {
        Timer clock;
        double imageTime = 0, saveTime = 0, blocked = 0;
        Decoder d;
        bool aligned = true;
        auto todo = wanted;
        auto process = [&](int i, CVPixelBufferRef pb) {
            @autoreleasepool {
                checkpoint();
                Timer phase;
                auto img = convert(pb, *impl, edge);
                double conversion = phase.ms();
                Timer encode;
                use(i, std::move(img));
                return pair{conversion, encode.ms()};
            }
        };
        deque<future<pair<double, double>>> pending;
        auto finish = [&] {
            Timer wait;
            auto [conversion, write] = pending.front().get();
            pending.pop_front();
            blocked += wait.ms();
            imageTime += conversion;
            saveTime += write;
        };
        CMTime seek = base ? pts(x.frames[order.at(base)]) : kCMTimeInvalid;
        impl->read(seek, [&](auto s, int n, CMTime p, CMTime, bool visible) {
            auto f = order.find(base + n);
            int i = f == order.end() ? -1 : f->second;
            if ((i < 0) != (!visible) || (visible && CMTimeCompare(pts(x.frames[i]), p) != 0)) {
                aligned = false;
                return false;
            }
            bool need = todo.contains(i);
            if (need && pending.size() == depth)
                finish();
            d.decode(s, need, [&](auto pb) {
                if (depth == 1) {
                    auto [conversion, write] = process(i, pb);
                    imageTime += conversion;
                    saveTime += write;
                    blocked += conversion + write;
                } else {
                    auto surface = make_shared<CFRef<CVPixelBufferRef>>(pb);
                    CVPixelBufferRetain(pb);
                    pending.push_back(async(launch::async, [&, i, surface] {
                        return process(i, surface->v);
                    }));
                }
                todo.erase(i);
            });
            return !todo.empty();
        });
        while (!pending.empty())
            finish();
        info["decode_ms"] = clock.ms() - blocked;
        info["convert_ms"] = imageTime;
        info["output_ms"] = saveTime;
        info["decoder"] = d.path;
        return aligned && todo.empty();
    };
    if (start && order.contains(start)) {
        try {
            if (attempt(start))
                return;
        } catch (Error &e) {
            if (e.status != 3)
                throw;
        }
        info["seek_fallback"] = true;
    }
    if (!attempt(0))
        fail(3, "index_mismatch", "表示番号とPTSが一致しません", "--refresh で索引を再作成してください");
}
static CGImageRef cg(const Image &img) {
    CFRef<CGContextRef> c(context(const_cast<Image &>(img)));
    return CGBitmapContextCreateImage(c);
}
static pose::Faces faceAngles(VNDetectFaceRectanglesRequest *request, const Image &img) {
    pose::Faces faces;
    if (request.results.count > 2)
        return {};
    constexpr double degrees = 180. / M_PI;
    for (VNFaceObservation *f in request.results) {
        CGRect r = f.boundingBox;
        if (!f.yaw || !f.pitch || !f.roll || f.confidence < .65 || abs(f.roll.doubleValue * degrees) > 35 ||
            min(r.size.width * img.w, r.size.height * img.h) < 32)
            return {};
        faces.push_back({CGRectGetMidX(r), CGRectGetMidY(r), r.size.width, r.size.height,
                         f.yaw.doubleValue * degrees, f.pitch.doubleValue * degrees});
    }
    sort(faces.begin(), faces.end(), [](const auto &a, const auto &b) { return a.x < b.x; });
    return faces;
}
static void useCPU(VNRequest *request) {
    auto *stages = [request supportedComputeStageDevicesAndReturnError:nullptr];
    for (VNComputeStage stage in stages)
        for (id device in stages[stage])
            if ([device isKindOfClass:MLCPUComputeDevice.class]) {
                [request setComputeDevice:device forComputeStage:stage];
                break;
            }
}
pose::Faces pose::detect(const Image &img, bool cpuOnly) {
    @autoreleasepool {
        CFRef<CGImageRef> source(cg(img));
        if (!source.v)
            return {};
        auto *request = [VNDetectFaceRectanglesRequest new];
        if (cpuOnly)
            useCPU(request);
        auto *handler = [[VNImageRequestHandler alloc] initWithCGImage:source.v options:@{}];
        if (![handler performRequests:@[ request ] error:nullptr])
            return {};
        return faceAngles(request, img);
    }
}

// Measure height perpendicular to the line joining the eye corners.
// Vision points are normalized to a non-square face rectangle.
static double openness(VNFaceLandmarkRegion2D *eye, double w, double h,
                       VNFaceLandmarkRegion2D *pupil, transition::Pupil &location) {
    if (eye.pointCount < 4)
        return 0;
    auto point = [&](NSUInteger i) {
        auto p = eye.normalizedPoints[i];
        return CGPointMake(p.x * w, p.y * h);
    };
    CGPoint origin{};
    double dx = 0, dy = 0, width2 = 0;
    for (NSUInteger i = 0; i < eye.pointCount; ++i)
        for (NSUInteger j = 0; j < i; ++j) {
            auto a = point(i), b = point(j);
            double x = b.x - a.x, y = b.y - a.y;
            if (x * x + y * y > width2) {
                width2 = x * x + y * y;
                origin = x > 0 ? a : b;
                dx = abs(x);
                dy = x > 0 ? y : -y;
            }
        }
    if (width2 < 12 * 12)
        return 0;
    double lo = 0, hi = 0;
    for (NSUInteger i = 0; i < eye.pointCount; ++i) {
        auto p = point(i);
        double cross = dx * (p.y - origin.y) - dy * (p.x - origin.x);
        lo = min(lo, cross);
        hi = max(hi, cross);
    }
    if (pupil.pointCount == 1 && hi > lo) {
        auto p = pupil.normalizedPoints[0];
        double x = p.x * w - origin.x, y = p.y * h - origin.y;
        location = {(dx * x + dy * y) / width2, (dx * y - dy * x - lo) / (hi - lo)};
    }
    return (hi - lo) / width2;
}
transition::EyeDetector transition::detector(bool cpuOnly) {
    auto *faces = [VNDetectFaceRectanglesRequest new];
    auto *landmarks = [VNDetectFaceLandmarksRequest new];
    if (cpuOnly) {
        useCPU(faces);
        useCPU(landmarks);
    }
    return [=](const Image &img) -> Eyes {
        @autoreleasepool {
            CFRef<CGImageRef> source(cg(img));
            if (!source.v)
                return {};
            auto *handler = [[VNImageRequestHandler alloc] initWithCGImage:source.v options:@{}];
            if (![handler performRequests:@[ faces ] error:nullptr])
                return {};
            auto angles = faceAngles(faces, img);
            if (angles.size() != 1 || abs(angles[0].yaw) > 60 || abs(angles[0].pitch) > 38)
                return {};
            landmarks.inputFaceObservations = faces.results;
            if (![handler performRequests:@[ landmarks ] error:nullptr] || landmarks.results.count != 1)
                return {};
            auto *face = landmarks.results.firstObject;
            double w = face.boundingBox.size.width * img.w, h = face.boundingBox.size.height * img.h;
            Eyes e{angles[0]};
            auto *lm = face.landmarks;
            e.left = openness(lm.leftEye, w, h, lm.leftPupil, e.l);
            e.right = openness(lm.rightEye, w, h, lm.rightPupil, e.r);
            return e;
        }
    };
}

// One handler per image, one set of requests per serial pass. The input
// already has the movie's display transform applied.
tracking::Detector tracking::detector(bool cpuOnly) {
    auto *faces = [VNDetectFaceRectanglesRequest new];
    auto *body = [VNDetectHumanBodyPoseRequest new];
    auto *hand = [VNDetectHumanHandPoseRequest new];
    if (cpuOnly)
        for (VNRequest *request in @[faces, body, hand])
            useCPU(request);
    hand.maximumHandCount = 4;
    return [=](const Image &img) {
        @autoreleasepool {
            Detection d;
            CFRef<CGImageRef> source(cg(img));
            if (!source.v)
                return d;
            auto *handler = [[VNImageRequestHandler alloc] initWithCGImage:source.v options:@{}];
            if (![handler performRequests:@[ faces, body, hand ] error:nullptr])
                return d;
            d.ok = true;
            d.faces = faceAngles(faces, img);
            auto store = [](Subject &s, const char *key, VNRecognizedPoint *p) {
                if (!p || p.confidence < .45 || !(p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1))
                    return;
                s.joints.emplace(key, Point{p.x, 1. - p.y, p.confidence});
            };
            for (VNHumanBodyPoseObservation *obs in body.results) {
                Subject s;
                auto add = [&](const char *key, VNHumanBodyPoseObservationJointName name) {
                    store(s, key, [obs recognizedPointForJointName:name error:nullptr]);
                };
                add("neck", VNHumanBodyPoseObservationJointNameNeck);
                add("nose", VNHumanBodyPoseObservationJointNameNose);
                add("root", VNHumanBodyPoseObservationJointNameRoot);
                add("left_shoulder", VNHumanBodyPoseObservationJointNameLeftShoulder);
                add("left_elbow", VNHumanBodyPoseObservationJointNameLeftElbow);
                add("left_wrist", VNHumanBodyPoseObservationJointNameLeftWrist);
                add("left_hip", VNHumanBodyPoseObservationJointNameLeftHip);
                add("left_knee", VNHumanBodyPoseObservationJointNameLeftKnee);
                add("left_ankle", VNHumanBodyPoseObservationJointNameLeftAnkle);
                add("right_shoulder", VNHumanBodyPoseObservationJointNameRightShoulder);
                add("right_elbow", VNHumanBodyPoseObservationJointNameRightElbow);
                add("right_wrist", VNHumanBodyPoseObservationJointNameRightWrist);
                add("right_hip", VNHumanBodyPoseObservationJointNameRightHip);
                add("right_knee", VNHumanBodyPoseObservationJointNameRightKnee);
                add("right_ankle", VNHumanBodyPoseObservationJointNameRightAnkle);
                auto a = s.point("left_shoulder"), b = s.point("right_shoulder");
                if (a && b && distance(a, b) > .03 && s.joints.size() >= 4) {
                    s.center = {(a.x + b.x) / 2, (a.y + b.y) / 2, min(a.confidence, b.confidence)};
                    d.bodies.push_back(std::move(s));
                }
            }
            for (VNHumanHandPoseObservation *obs in hand.results) {
                Subject s;
                auto add = [&](const char *key, VNHumanHandPoseObservationJointName name) {
                    store(s, key, [obs recognizedPointForJointName:name error:nullptr]);
                };
                add("wrist", VNHumanHandPoseObservationJointNameWrist);
                add("thumb_cmc", VNHumanHandPoseObservationJointNameThumbCMC);
                add("thumb_mp", VNHumanHandPoseObservationJointNameThumbMP);
                add("thumb_ip", VNHumanHandPoseObservationJointNameThumbIP);
                add("thumb_tip", VNHumanHandPoseObservationJointNameThumbTip);
                add("index_mcp", VNHumanHandPoseObservationJointNameIndexMCP);
                add("index_pip", VNHumanHandPoseObservationJointNameIndexPIP);
                add("index_dip", VNHumanHandPoseObservationJointNameIndexDIP);
                add("index_tip", VNHumanHandPoseObservationJointNameIndexTip);
                add("middle_mcp", VNHumanHandPoseObservationJointNameMiddleMCP);
                add("middle_pip", VNHumanHandPoseObservationJointNameMiddlePIP);
                add("middle_dip", VNHumanHandPoseObservationJointNameMiddleDIP);
                add("middle_tip", VNHumanHandPoseObservationJointNameMiddleTip);
                add("ring_mcp", VNHumanHandPoseObservationJointNameRingMCP);
                add("ring_pip", VNHumanHandPoseObservationJointNameRingPIP);
                add("ring_dip", VNHumanHandPoseObservationJointNameRingDIP);
                add("ring_tip", VNHumanHandPoseObservationJointNameRingTip);
                add("little_mcp", VNHumanHandPoseObservationJointNameLittleMCP);
                add("little_pip", VNHumanHandPoseObservationJointNameLittlePIP);
                add("little_dip", VNHumanHandPoseObservationJointNameLittleDIP);
                add("little_tip", VNHumanHandPoseObservationJointNameLittleTip);
                auto a = s.point("wrist"), b = s.point("middle_mcp");
                if (a && b && s.joints.size() >= 5) {
                    s.center = {(a.x + b.x) / 2, (a.y + b.y) / 2, min(a.confidence, b.confidence)};
                    d.hands.push_back(std::move(s));
                }
            }
            return d;
        }
    };
}
static void writeImage(const Image &img, Path path) {
    @autoreleasepool {
        if (path.extension() == ".png") {
            savePng(img, path);
            return;
        }
        CFRef<CGImageRef> source(cg(img));
        bool png = path.extension() == ".png";
        NSMutableData *bytes = [NSMutableData data];
        CFRef<CGImageDestinationRef> d(CGImageDestinationCreateWithData(
            (__bridge CFMutableDataRef)bytes, png ? CFSTR("public.png") : CFSTR("public.jpeg"), 1, nullptr));
        if (!d.v)
            fail(6, "encode", "画像の保存に失敗しました");
        NSDictionary *settings = @{(id)kCGImageDestinationLossyCompressionQuality : @0.91};
        CGImageDestinationAddImage(d, source, png ? nullptr : (__bridge CFDictionaryRef)settings);
        if (!CGImageDestinationFinalize(d))
            fail(6, "encode", "画像の保存に失敗しました");
        atomicWrite(path, string((const char *)bytes.bytes, bytes.length));
    }
}
void save(const Image &img, Path path) {
    writeImage(img, path);
    if (path.parent_path().parent_path() == cache())
        atomicWrite(path.string() + ".id", fingerprint(path));
}
bool validImage(Path p) {
    if (!fs::is_regular_file(p) || !fs::file_size(p) || fs::is_symlink(p))
        return false;
    if (p.parent_path().parent_path() == cache()) {
        auto stamp = Path(p.string() + ".id");
        if (!fs::is_regular_file(stamp) || readFile(stamp) != fingerprint(p))
            return false;
    }

    ifstream f(p, ios::binary);
    if (!f)
        return false;
    char end[12] = {};
    if (p.extension() == ".png") {
        f.seekg(-12, ios::end);
        return f.read(end, 12) && !memcmp(end, "\0\0\0\0IEND\xae\x42\x60\x82", 12);
    }
    f.seekg(-2, ios::end);
    return f.read(end, 2) && uint8_t(end[0]) == 255 && uint8_t(end[1]) == 217;
}
Image overview(const map<int, Image> &imgs, const Index &x) {
    @autoreleasepool {
        auto &first = imgs.begin()->second;
        double ratio = 384. / max(first.w, first.h);
        int w = max(120, int(round(first.w * ratio))), h = int(round(first.h * ratio));
        int cols = imgs.size() == 9 ? 3 : min<int>(4, imgs.size()), rows = (imgs.size() + cols - 1) / cols;
        Image out((w + 12) * cols + 12, (h + 44) * rows + 12);
        CFRef<CGContextRef> c(context(out));
        CGContextSetRGBFillColor(c, .06, .075, .095, 1);
        CGContextFillRect(c, CGRectMake(0, 0, out.w, out.h));
        CFRef<CTFontRef> font(CTFontCreateWithName(CFSTR("Menlo-Bold"), min(16., w / 11.), nullptr));
        CFRef<CGColorRef> color(CGColorCreateGenericRGB(.92, .96, 1, 1));
        NSDictionary *attrs = @{
            (id)kCTFontAttributeName : (__bridge id)font.v,
            (id)kCTForegroundColorAttributeName : (__bridge id)color.v
        };
        int cell = 0;
        for (auto &[i, img] : imgs) {
            int a = 12 + (cell % cols) * (w + 12), b = out.h - 12 - (cell / cols) * (h + 44) - h;
            CFRef<CGImageRef> src(cg(img));
            double dw = img.w * ratio;
            CGContextDrawImage(c, CGRectMake(a + (w - dw) / 2, b, dw, h), src);
            int64_t t = llround(x.time(i) * 1000);
            auto label = [NSString
                stringWithFormat:@"#%d  %02lld:%02lld.%03lld", i, t / 60000, (t / 1000) % 60, t % 1000];
            auto text = [[NSAttributedString alloc] initWithString:label attributes:attrs];
            CFRef<CTLineRef> line(CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text));
            CGContextSetTextPosition(c, a + 2, b - 22);
            CTLineDraw(line, c);
            cell++;
        }
        return out;
    }
}
J difference(const Image &a, const Image &b, Path path) {
    Image both(a.w * 2, a.h), delta(a.w, a.h);
    double sum = 0;
    for (int y = 0; y < a.h; y++) {
        int off = y * a.w * 4;
        memcpy(&both.pixels[off * 2], &a.pixels[off], a.w * 4);
        memcpy(&both.pixels[off * 2 + a.w * 4], &b.pixels[off], a.w * 4);
        for (int k = off; k < off + a.w * 4; k += 4) {
            int d[3];
            for (int j = 0; j < 3; j++) {
                d[j] = a.pixels[k + j] - b.pixels[k + j];
                delta.pixels[k + j] = abs(d[j]);
            }
            sum += abs(.2126 * d[0] + .7152 * d[1] + .0722 * d[2]);
        }
    }
    auto pair = path.string() + "-pair.png", diff = path.string() + "-diff.png";
    save(both, pair);
    save(delta, diff);
    return {{"pair", pair}, {"absolute", diff}, {"luma_diff", sum / (255. * a.w * a.h)}};
}
uint64_t peakFootprint() {
    struct rusage_info_v4 r = {};
    proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&r);
    return r.ri_lifetime_max_phys_footprint;
}
