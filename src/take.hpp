#pragma once
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <chrono>
#include <set>
#include <span>
#include <csignal>
#include <map>
#include <string>
#include <functional>
#include <vector>
using namespace std;
namespace fs = std::filesystem;
using J = nlohmann::json;
using Path = fs::path;
using Clock = chrono::steady_clock;
struct Timer {
    Clock::time_point start = Clock::now();
    double ms() const { return chrono::duration<double, milli>(Clock::now() - start).count(); }
};
struct Error {
    int status;
    string code, message, recovery;
};
[[noreturn]] inline void fail(int status, string code, string message,
                              string recovery = "takecheck --help を確認してください") {
    throw Error{status, code, message, recovery};
}
extern volatile sig_atomic_t cancelled;
inline void checkpoint() {
    if (cancelled)
        fail(130, "interrupted", "処理を中断しました", "再実行してください");
}
struct Options {
    string cmd, sub, time, range;
    vector<string> args;
    Path out, prompt;
    bool fast = false, track = false, automatic = false, refresh = false, json = false, help = false;
};
struct Stamp {
    int64_t pts;
    int scale;
    int64_t duration;
    int dscale;
    int decode, sync;
    double seconds() const { return double(pts) / scale; }
};
// Private on-disk index. Field names are stored once in the public frame
// response, not repeated for every timestamp on a cache lookup.
inline void to_json(J &j, const Stamp &s) {
    j = J::array({s.pts, s.scale, s.duration, s.dscale, s.decode, s.sync});
}
inline void from_json(const J &j, Stamp &s) {
    s = {j.at(0), j.at(1), j.at(2), j.at(3), j.at(4), j.at(5)};
}
struct Index {
    vector<Stamp> frames;
    string decoder;
    vector<J> motion;
    J regions = J::array();
    double regionMs = 0;
    double time(int i) const { return frames.at(i).seconds() - frames.front().seconds(); }
    double end(int i) const {
        auto &s = frames[i];
        return time(i) + double(s.duration) / s.dscale;
    }
    int size() const { return (int)frames.size(); }
    int atTime(string t) const;
    pair<int, int> range(const string &) const;
    J ref(int i) const;
};
struct Image {
    int w = 0, h = 0;
    vector<uint8_t> pixels; // RGBA
    Image(int w = 0, int h = 0) : w(w), h(h), pixels(size_t(w) * h * 4) {}
};
using Handler = function<void(int, Image &&)>;
namespace tracking {
struct Stream;
}
enum class OutputOrder { Serial, Independent };
struct Movie {
    struct Impl;
    shared_ptr<Impl> impl;
    J info;
    Movie(const Path &);
    Index scan(bool motion, map<int, Image> *cells = nullptr, tracking::Stream *stream = nullptr);
    void extract(const Index &, set<int> frames, int edge, Handler use, OutputOrder = OutputOrder::Serial);
};
void save(const Image &, Path);
bool validImage(Path);
Image scaled(const Image &, int edge);
Image overview(const map<int, Image> &, const Index &);
J difference(const Image &, const Image &, Path);
J systemInfo();
J resources();
Path support();
Path cache();
void mkdirs(Path);
Path uniqueDir(Path);
void atomicWrite(Path, const string &);
void exportFile(const Path &, const Path &);
string readFile(Path, int status = 3);
string digest(string_view);
string hashFile(Path);
string fingerprint(Path);
J readJson(Path);
struct Lock {
    int fd = -1;
    explicit Lock(Path, bool block = true);
    ~Lock();
    Lock(const Lock &) = delete;
};
struct Job {
    Options opts;
    Path source, root, dir;
    string identity, key;
    J timings = J::object();
    vector<string> warnings;
    unique_ptr<Lock> lock;
    unique_ptr<Movie> video;
    Index idx;
    map<int, Image> thumbnails;
    shared_ptr<tracking::Stream> stream;
    bool hit = false, cacheChanged = false;
    Job(Options, Path);
    void validate() const;
    void index(bool motion);
    Movie &movie();
    Path file(int i, string ext = ".png") const;
    J frame(int i, string ext = ".png") const;
    bool render(set<int>, int edge = 0);
    J sheet();
    J run();
};
map<int, string> select(const Index &, int first, int last, int count, bool changes);
J storage(bool prune);
void recordOutput(Path);
J response(string, J, const vector<string> &, const Error * = nullptr);
extern Path executable;
J models(bool install = false);
Path modelFile(int i);
J daemon(string action);
int serve();
inline constexpr size_t maxRgbBytes = 12 * 1024 * 1024;
J rpc(J request, span<const uint8_t> rgb = {});
J inference(const J &, span<const uint8_t> rgb);
J ai(Options, vector<string> &, optional<Error> &);
void savePng(const Image &, Path);
J benchmark(Options);
uint64_t peakFootprint();
int memoryPressure();
void trimCache();
