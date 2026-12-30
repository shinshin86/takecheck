#include "tracking.hpp"
#include "regions.hpp"
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
extern char **environ;

namespace tracking {
namespace {
// A slow Neural Engine load locks Vision even for independent handlers.
// Probe once per CLI process on a blank image, without sharing the movie,
// file descriptors or the inference worker with the child.
bool slowStart() {
    if (executable.empty())
        return false;
    string bin = executable.string(), action = "_vision_probe";
    char *args[] = {bin.data(), action.data(), nullptr};
    posix_spawnattr_t attr;
    if (posix_spawnattr_init(&attr))
        return false;
    pid_t pid;
    int error = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
    if (!error)
        error = posix_spawn(&pid, bin.c_str(), nullptr, &attr, args, environ);
    posix_spawnattr_destroy(&attr);
    if (error)
        return false;
    Timer timer;
    int status;
    while (!cancelled && timer.ms() < 400) {
        auto done = waitpid(pid, &status, WNOHANG);
        if (done == pid)
            return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
        if (done < 0 && errno != EINTR)
            return false;
        this_thread::sleep_for(chrono::milliseconds(5));
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return true;
}
} // namespace
void Stream::begin(const Index &x) {
    ids = pose::sampleFrames(x);
    if (ids.empty()) {
        double step = max(.32, x.end(x.size() - 1) / 90);
        for (int i = 0; i < x.size(); ++i)
            if (ids.empty() || x.time(i) - x.time(*ids.rbegin()) >= step)
                ids.insert(i);
    }
    if (x.time(x.size() - 1) - x.time(*ids.rbegin()) >= .15)
        ids.insert(x.size() - 1);
    Timer setup;
    static const bool cpuOnly = slowStart();
    cpuFallback = cpuOnly;
    detect = detector(cpuOnly);
    setupMs = setup.ms();
}
void Stream::finish() {
    if (pending.valid())
        pending.get();
}
void Stream::push(int frame, Image image) {
    finish();
    if (!failed) {
        pending = async(launch::async, [this, frame, image = std::move(image)] {
            Timer timer;
            auto item = detect(image);
            double ms = timer.ms();
            if (samples.empty())
                firstMs = ms;
            detectionMs += ms;
            failed = !item.ok;
            samples[frame] = std::move(item);
        });
    }
}
namespace {
J coordinates(Point p) {
    return J::array({round(p.x * 10000) / 10000, round(p.y * 10000) / 10000, round(p.confidence * 100) / 100});
}
J objects(const vector<Subject> &subjects) {
    J result = J::array();
    for (const auto &s : subjects) {
        J points = J::object();
        for (auto &[name, p] : s.joints)
            points[name] = coordinates(p);
        result.push_back({{"track", s.id}, {"center", coordinates(s.center)}, {"points", std::move(points)}});
    }
    return result;
}
const Subject *findTrack(const vector<Subject> &subjects, int id) {
    for (const auto &s : subjects)
        if (s.id == id)
            return &s;
    return nullptr;
}
J event(const Index &x, string kind, int a, int b, string text) {
    return {{"kind", kind}, {"frames", {a, b}}, {"interval_s", {x.time(a), x.end(b)}}, {"summary", text}};
}
void movement(const Index &x, const map<int, Detection> &samples, J &events) {
    if (samples.size() < 3)
        return;
    map<pair<string, int>, int> last;
    for (auto it = next(samples.begin(), 2); it != samples.end(); ++it) {
        auto mid = prev(it), start = prev(mid);
        for (bool hand : {false, true}) {
            auto list = [hand](auto pos) -> const vector<Subject> & {
                return hand ? pos->second.hands : pos->second.bodies;
            };
            for (const auto &c : list(it)) {
                auto *a = findTrack(list(start), c.id), *b = findTrack(list(mid), c.id);
                if (!a || !b)
                    continue;
                auto emit = [&](string key, string text) {
                    auto &boundary = last[{key, c.id}];
                    if (boundary > start->first)
                        return;
                    boundary = it->first;
                    J e = event(x, key, start->first, it->first, text);
                    e["track"] = c.id;
                    e["observations"] = {start->first, mid->first, it->first};
                    events.push_back(std::move(e));
                };
                if (hand) {
                    int delta = handReversal(*a, *b, c);
                    if (delta)
                        emit("hand_reversal", delta > 0 ? "手が画面下へ動いてから上へ戻る"
                                                      : "手が画面上へ動いてから下へ戻る");
                } else {
                    for (string side : {"left", "right"}) {
                        int delta = wristShift(*a, *b, c, side);
                        if (delta)
                            emit(side + "_wrist", string("肩に対して手首が") + (delta < 0 ? "上がる" : "下がる"));
                    }
                }
                double dx = c.center.x - a->center.x, dy = c.center.y - a->center.y;
                double span = hypot(dx, dy), step1 = distance(a->center, b->center),
                       step2 = distance(b->center, c.center);
                if (span < (hand ? .10 : .085) || step1 + step2 > 1.15 * span || min(step1, step2) < .015)
                    continue;
                string dir = abs(dx) > abs(dy) ? (dx > 0 ? "右" : "左") : (dy > 0 ? "下" : "上");
                emit(hand ? "hand" : "torso", string(hand ? "手" : "上体") + "が画面" + dir + "へ移動");
            }
        }
    }
}

// Local maxima are review candidates only. A large change need not
// correspond to a collision or a shot boundary.
vector<int> peaks(const Index &x) {
    vector<int> candidates;
    for (int i = 1; i < x.size(); ++i) {
        double value = changeScore(x, i);
        if (value >= .055 && value > changeScore(x, i - 1) &&
            (i + 1 == x.size() || value >= changeScore(x, i + 1)))
            candidates.push_back(i);
    }
    sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        double l = changeScore(x, a), r = changeScore(x, b);
        return l == r ? a < b : l > r;
    });
    vector<int> result;
    for (int i : candidates) {
        if (none_of(result.begin(), result.end(), [&](int j) { return abs(x.time(i) - x.time(j)) < .36; }))
            result.push_back(i);
        if (result.size() == 8)
            break;
    }
    return result;
}

vector<int> choose(const Index &x, const vector<int> &changes, const J &events) {
    int last = x.size() - 1;
    set<int> frames{0, last};
    // Save room for the quiet intervals too.
    for (size_t k = 0; k < min<size_t>(changes.size(), 3); ++k)
        frames.insert(changes[k]);
    for (auto &e : events) {
        if (frames.size() >= 7)
            break;
        if (e["kind"] == "hand_reversal")
            frames.insert(e["observations"][1].get<int>());
        frames.insert(e["frames"][1].get<int>());
    }
    regions::selectFrames(x, frames);
    // At a motion peak the subject is often blurred. Include the result of
    // the movement inside the same shot, without displacing both endpoints.
    for (int i : changes) {
        if (frames.size() >= 8)
            break;
        int n = i;
        while (n < last && x.time(n + 1) - x.time(i) <= .25 &&
               changeScore(x, n + 1) <= cutThreshold && x.time(n + 1) <= x.end(n) + 1e-6)
            ++n;
        if (x.time(n) - x.time(i) > .1)
            frames.insert(n);
    }
    while (frames.size() < 9) {
        int best = -1;
        double width = -1;
        for (auto it = frames.begin(); next(it) != frames.end(); ++it) {
            int a = *it, b = *next(it);
            if (b <= a + 1 || x.time(b) - x.time(a) <= width)
                continue;
            width = x.time(b) - x.time(a);
            double target = x.time(a) + width / 2;
            best = a + 1;
            for (int i = a + 2; i < b && abs(x.time(i) - target) < abs(x.time(best) - target); ++i)
                best = i;
        }
        if (best < 0)
            break;
        frames.insert(best);
    }
    return {frames.begin(), frames.end()};
}
J measure(Job &job) {
    const auto &x = job.idx;
    auto changes = peaks(x);
    if (!job.stream) {
        job.stream = make_shared<Stream>();
        job.stream->begin(x);
        job.movie().extract(x, job.stream->ids, 640,
                            [&](int n, Image &&img) { job.stream->push(n, std::move(img)); });
    }
    job.stream->finish();
    // Detection overlaps indexing. These are diagnostics, not extra phases.
    job.timings["vision_setup_ms"] = job.stream->setupMs;
    job.timings["vision_first_ms"] = job.stream->firstMs;
    job.timings["vision_total_ms"] = job.stream->detectionMs;
    job.timings["vision_cpu_fallback"] = job.stream->cpuFallback;
    auto &samples = job.stream->samples;
    bool failed = job.stream->failed || samples.size() != job.stream->ids.size();
    if (failed)
        job.warnings.push_back("Visionの追跡が中断しました。画面の変化は全コマで計測しています");
    vector<int> ids;
    int serial = 0, faces = 0, bodies = 0, hands = 0;
    J rows = J::array(), events = J::array();
    vector<pose::Sample> poses;
    vector<Subject> empty;
    WristLinks previous;
    for (auto it = samples.begin(); it != samples.end(); ++it) {
        auto &[n, item] = *it;
        if (item.ok)
            ids.push_back(n);
        bool join = it != samples.begin() && continuous(x, prev(it)->first, n);
        link(join ? prev(it)->second.bodies : empty, item.bodies, serial, .14);
        link(join ? prev(it)->second.hands : empty, item.hands, serial, .18);
        faces += !item.faces.empty();
        bodies += !item.bodies.empty();
        hands += !item.hands.empty();
        J angles = J::array();
        for (auto f : item.faces)
            angles.push_back({{"x", f.x}, {"y", 1 - f.y}, {"width", f.width}, {"height", f.height},
                              {"yaw_deg", f.yaw}, {"pitch_deg", f.pitch}});
        poses.push_back({n, item.faces});
        auto wrists = wristLinks(item);
        rows.push_back({{"frame", n}, {"time_s", x.time(n)}, {"faces", std::move(angles)},
                        {"wrist_links", stableWrists(previous, wrists)},
                        {"bodies", objects(item.bodies)}, {"hands", objects(item.hands)}, {"ok", item.ok}});
        previous = std::move(wrists);
    }
    for (int direction : {-1, 1}) {
        if (auto t = pose::findTurn(x, poses, {direction, 0})) {
            auto &a = poses[t->first], &b = poses[t->last];
            string side = direction < 0 ? "左" : "右";
            J e = event(x, "head_turn", a.frame, b.frame, "顔が画面" + side + "を向く");
            e["yaw_deg"] = {a.faces[t->slot].yaw, b.faces[t->slot].yaw};
            e["x"] = {a.faces[t->slot].x, b.faces[t->slot].x};
            events.push_back(std::move(e));
        }
    }
    movement(x, samples, events);
    auto keyframes = choose(x, changes, events);
    for (int n : changes) {
        J e = event(x, "change", n - 1, n, "画面の変化が大きい箇所");
        e["score"] = changeScore(x, n);
        events.push_back(std::move(e));
    }
    stable_sort(events.begin(), events.end(), [](const auto &a, const auto &b) {
        return a.at("frames")[0] < b.at("frames")[0];
    });
    string summary;
    for (auto &e : events) {
        string text = e["summary"];
        if (summary.find(text) == string::npos)
            summary += (summary.empty() ? "" : "、") + text;
    }
    if (summary.empty())
        summary = "追跡から動作を特定できません";
    J brief = {{"summary", summary}, {"events", events}, {"keyframes", keyframes},
               {"regions", x.regions},
               {"sampled_frames", ids}, {"complete", !failed},
               {"detected_frames", {{"face", faces}, {"body", bodies}, {"hand", hands}}}};
    return {{"tracking", std::move(brief)}, {"samples", std::move(rows)}};
}
} // namespace

J run(Job &job, vector<pose::Sample> *poses, J *samples) {
    Timer timer;
    const auto path = job.root / "tracking-v6.json";
    J result;
    if (!job.opts.refresh && !fs::is_symlink(path)) {
        auto stored = readJson(path);
        if (stored.is_object() && stored.contains("data") && stored.contains("sha") &&
            stored.at("sha") == digest(stored["data"].dump()))
            result = std::move(stored["data"]);
    }
    bool hit = !result.is_null();
    if (!hit) {
        result = measure(job);
        job.validate();
        if (result["tracking"]["complete"] == true) {
            atomicWrite(path, J{{"sha", digest(result.dump())}, {"data", result}}.dump());
            job.cacheChanged = true;
        }
    }
    if (poses) {
        poses->clear();
        for (auto &s : result.at("samples")) {
            pose::Sample p{s.at("frame"), {}};
            for (auto &f : s.at("faces"))
                p.faces.push_back({f["x"], 1. - f["y"].get<double>(), f["width"], f["height"], f["yaw_deg"],
                                   f["pitch_deg"]});
            poses->push_back(std::move(p));
        }
    }
    J brief = result.at("tracking");
    brief["cache_hit"] = hit;
    if (job.dir != job.root) {
        atomicWrite(job.dir / "tracking.json", result.dump());
        brief["tracking_path"] = (job.dir / "tracking.json").string();
    } else if (brief["complete"] == true)
        brief["tracking_path"] = path.string();
    auto sheet = job.root / "tracked.jpg";
    if (!hit || !validImage(sheet) || readJson(job.root / "tracked-cells.json") != brief["keyframes"]) {
        set<int> selected = brief["keyframes"].get<set<int>>();
        map<int, Image> views;
        for (int n : selected)
            views.try_emplace(n);
        job.movie().extract(job.idx, selected, 384, [&](int n, Image &&img) { views.at(n) = std::move(img); },
                            OutputOrder::Independent);
        save(overview(views, job.idx), sheet);
        atomicWrite(job.root / "tracked-cells.json", brief["keyframes"].dump());
        job.cacheChanged = true;
    }
    if (job.dir != job.root)
        exportFile(sheet, job.dir / "tracked.jpg");
    brief["overview"] = (job.dir / "tracked.jpg").string();
    if (samples)
        *samples = std::move(result.at("samples"));
    job.timings["tracking_ms"] = timer.ms();
    return brief;
}
} // namespace tracking
