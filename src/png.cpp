#include "take.hpp"
#include <zlib.h>
#include <arm_neon.h>

namespace {
void word(string &s, uint32_t value) {
    value = __builtin_bswap32(value);
    s.append(reinterpret_cast<const char *>(&value), 4);
}
void chunk(string &png, string_view name, string_view body) {
    word(png, body.size());
    auto start = png.size();
    png.append(name);
    png.append(body);
    word(png, crc32(0, (const Bytef *)png.data() + start, 4 + body.size()));
}
} // namespace
// Opaque sRGB. Stream unfiltered RGB rows through zlib, keeping only one
// scanline plus the compressed bytes alongside the original pixel buffer.
void savePng(const Image &img, Path path) {
    // Only touch the pages actually filled by zlib. Zeroing the worst-case
    // allocation would dirty a full RGB frame for every output.
    const auto capacity = compressBound((img.w * 3 + 1) * img.h);
    auto data = make_unique_for_overwrite<Bytef[]>(capacity);
    vector<uint8_t> row(1 + img.w * 3);
    z_stream z = {};
    if (deflateInit(&z, Z_BEST_SPEED) != Z_OK)
        fail(5, "memory", "PNG用メモリを確保できません");
    z.next_out = data.get();
    z.avail_out = capacity;
    for (int y = 0; y < img.h; y++) {
        const auto *p = img.pixels.data() + size_t(y) * 4 * img.w;
        auto dst = row.data() + 1;
        int x = 0;
        for (; x + 16 <= img.w; x += 16) {
            auto rgba = vld4q_u8(p + x * 4);
            uint8x16x3_t rgb{rgba.val[0], rgba.val[1], rgba.val[2]};
            vst3q_u8(dst + x * 3, rgb);
        }
        for (; x < img.w; x++)
            memcpy(dst + x * 3, p + x * 4, 3);
        z.next_in = row.data();
        z.avail_in = row.size();
        if (deflate(&z, y == img.h - 1 ? Z_FINISH : Z_NO_FLUSH) != (y == img.h - 1 ? Z_STREAM_END : Z_OK)) {
            deflateEnd(&z);
            fail(6, "png", "PNGの圧縮に失敗しました");
        }
    }
    const auto size = z.total_out;
    deflateEnd(&z);
    string png = "\x89PNG\r\n\x1a\n", header;
    png.reserve(size + 80);
    word(header, img.w);
    word(header, img.h);
    header.append("\x08\x02\0\0\0", 5);
    chunk(png, "IHDR", header);
    chunk(png, "sRGB", string(1, 0));
    chunk(png, "IDAT", string_view(reinterpret_cast<const char *>(data.get()), size));
    chunk(png, "IEND", {});
    atomicWrite(path, png);
}
