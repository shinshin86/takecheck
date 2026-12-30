#include "sequence.hpp"
#include "take.hpp"
#include "selection.hpp"
#include "tracking.hpp"
#include <CommonCrypto/CommonDigest.h>
#include <sqlite3.h>
#include <future>
#include <charconv>
#include <sys/stat.h>
#include <sys/clonefile.h>
#include <fcntl.h>
#include <unistd.h>

volatile sig_atomic_t cancelled = 0;
Path executable;
Path support() {
    if (auto h = getenv("TAKECHECK_HOME"))
        return fs::absolute(h) / "support";
    return Path(getenv("HOME")) / "Library/Application Support/TakeCheck";
}
Path cache() {
    if (auto h = getenv("TAKECHECK_HOME"))
        return fs::absolute(h) / "cache";
    return Path(getenv("HOME")) / "Library/Caches/TakeCheck";
}
void mkdirs(Path p) {
    error_code e;
    fs::create_directories(p, e);
    if (e || !fs::is_directory(p))
        fail(6, "directory", "出力ディレクトリを作成できません", "空き容量と権限を確認してください");
}
Path uniqueDir(Path p) {
    mkdirs(p);
    string name = (p / "takecheck-XXXXXXXX").string();
    if (!mkdtemp(name.data()))
        fail(6, "write_failed", "出力先に書き込めません", "--out に書き込める場所を指定してください");
    return fs::absolute(name);
}
Lock::Lock(Path p, bool block) {
    mkdirs(p.parent_path());
    fd = open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        fail(6, "lock", "ロックを作成できません");
    if (flock(fd, LOCK_EX | (block ? 0 : LOCK_NB))) {
        close(fd);
        fd = -1;
        if (block)
            fail(6, "lock", "ロックに失敗しました");
    }
}
Lock::~Lock() {
    if (fd >= 0)
        close(fd);
}
void atomicWrite(Path p, const string &bytes) {
    mkdirs(p.parent_path());
    string tmp = p.string() + ".XXXXXX";
    int fd = mkstemp(tmp.data());
    if (fd < 0)
        fail(6, "write_failed", "一時ファイルを作成できません");
    size_t offset = 0;
    while (offset < bytes.size()) {
        auto n = write(fd, bytes.data() + offset, bytes.size() - offset);
        if (n <= 0)
            break;
        offset += n;
    }
    if (close(fd) || offset != bytes.size() || rename(tmp.c_str(), p.c_str())) {
        unlink(tmp.c_str());
        fail(6, "write_failed", "書き込みに失敗しました", "空き容量と権限を確認してください");
    }
}
void exportFile(const Path &source, const Path &dest) {
    // APFS gives the export its own inode without copying the image data.
    if (!clonefile(source.c_str(), dest.c_str(), CLONE_NOFOLLOW))
        return;
    Path tmp = dest.string() + ".part";
    fs::copy_file(source, tmp);
    fs::rename(tmp, dest);
}
string readFile(Path p, int status) {
    ifstream f(p, ios::binary | ios::ate);
    if (!f || !fs::is_regular_file(p) || f.tellg() < 0)
        fail(status, "read_failed", "ファイルを読み取れません", "入力パスと権限を確認してください");
    string bytes(size_t(f.tellg()), '\0');
    f.seekg(0);
    if (!f.read(bytes.data(), bytes.size()))
        fail(status, "read_failed", "ファイルを読み取れません");
    return bytes;
}
J readJson(Path p) {
    ifstream in(p);
    if (!in)
        return nullptr;
    J j = J::parse(in, nullptr, false);
    return j.is_discarded() ? J(nullptr) : j;
}
static string finishHash(CC_SHA256_CTX &ctx) {
    uint8_t bytes[32];
    CC_SHA256_Final(bytes, &ctx);
    string s;
    for (auto b : bytes) {
        const char *hex = "0123456789abcdef";
        s += hex[b >> 4];
        s += hex[b & 15];
    }
    return s;
}
string digest(string_view s) {
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    CC_SHA256_Update(&ctx, s.data(), s.size());
    return finishHash(ctx);
}
string hashFile(Path p) {
    ifstream f(p, ios::binary);
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    vector<char> buf(1 << 20);
    do {
        checkpoint();
        f.read(buf.data(), buf.size());
        CC_SHA256_Update(&ctx, buf.data(), f.gcount());
    } while (f);
    if (!f.eof())
        fail(3, "read_failed", "ハッシュ計算に失敗しました");
    return finishHash(ctx);
}
string fingerprint(Path p) {
    struct stat s;
    if (stat(p.c_str(), &s) || access(p.c_str(), R_OK))
        fail(3, errno == EACCES ? "permission" : "input_missing", "入力を開けません",
             "パスと読み取り権限を確認してください");
    if (!S_ISREG(s.st_mode))
        fail(3, "invalid_file", "通常ファイルを指定してください");
    if (!s.st_size)
        fail(3, "empty", "0バイトのファイルです");
    return digest(J::array({s.st_dev, s.st_ino, s.st_size, s.st_mtimespec.tv_sec, s.st_mtimespec.tv_nsec,
                            s.st_ctimespec.tv_sec, s.st_ctimespec.tv_nsec})
                      .dump());
}
struct DB {
    sqlite3 *db = nullptr;
    DB() {
        mkdirs(support());
        if (sqlite3_open((support() / "index.sqlite").c_str(), &db) != SQLITE_OK)
            fail(6, "database", "索引を開けません");
        sqlite3_busy_timeout(db, 10000);
        exec("CREATE TABLE IF NOT EXISTS files (id TEXT PRIMARY KEY, sha TEXT); CREATE TABLE IF NOT EXISTS "
             "outputs(path TEXT PRIMARY KEY)");
    }
    ~DB() { sqlite3_close(db); }
    void exec(const char *sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
            fail(6, "database", "索引を更新できません");
    }
    vector<string> query(const char *sql, string v = "", string w = "") {
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK)
            fail(6, "database", "索引を参照できません");
        if (!v.empty())
            sqlite3_bind_text(stmt, 1, v.c_str(), -1, SQLITE_TRANSIENT);
        if (!w.empty())
            sqlite3_bind_text(stmt, 2, w.c_str(), -1, SQLITE_TRANSIENT);
        vector<string> rows;
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
            rows.emplace_back((const char *)sqlite3_column_text(stmt, 0));
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE)
            fail(6, "database", "索引の更新に失敗しました");
        return rows;
    }
};
void recordOutput(Path p) {
    DB().query("INSERT OR IGNORE INTO outputs VALUES (?)", p.string());
}
uint64_t usage(Path p) {
    error_code ec;
    uint64_t n = 0;
    if (!fs::is_directory(p, ec) || fs::is_symlink(p, ec))
        return 0;
    for (auto &f : fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec)) {
        if (!f.is_symlink(ec) && f.is_regular_file(ec)) {
            auto b = f.file_size(ec);
            if (!ec)
                n += b;
        }
    }
    return n;
}
J storage(bool prune) {
    mkdirs(cache());
    Lock serial(support() / "prune.lock");
    uint64_t limit = 5000000000ULL, total = 0, removed = 0, exported = 0;
    if (auto v = getenv("TAKECHECK_CACHE_BYTES")) {
        uint64_t cap;
        if (from_chars(v, v + strlen(v), cap).ec == errc())
            limit = min(limit, cap);
    }
    multimap<fs::file_time_type, pair<Path, uint64_t>> lru;
    for (auto &f : fs::directory_iterator(cache())) {
        auto name = f.path().filename().string();
        if (f.is_symlink() || !f.is_directory() || name.size() != 64 ||
            name.find_first_not_of("0123456789abcdef") != string::npos || !fs::exists(f.path() / ".owned"))
            continue;
        auto n = usage(f);
        total += n;
        lru.emplace(f.last_write_time(), pair{f.path(), n});
    }
    if (prune)
        for (auto &[_, item] : lru) {
            if (total <= limit)
                break;
            auto [p, n] = item;
            Lock l(support() / "locks" / p.filename(), false);
            if (l.fd < 0)
                continue;
            if (fs::exists(p) && fs::last_write_time(p) == _) {
                fs::remove_all(p);
                removed += n;
                total -= n;
            }
        }
    for (auto &s : DB().query("SELECT path FROM outputs"))
        exported += usage(s);
    auto saved = usage(support());
    return {{"cache_bytes", total},
            {"limit_bytes", limit},
            {"removed_bytes", removed},
            {"analysis_bytes", usage(support() / "reports")},
            {"explicit_bytes", exported},
            {"support_bytes", saved},
            {"total_bytes", saved + exported + total}};
}

map<int, string> select(const Index &x, int a, int b, int n, bool changes) {
    map<int, string> out{{a, "first"}};
    if (b > a)
        out[b] = "last";
    auto add = [&](int i, string why) {
        if (i >= a && i <= b && (int)out.size() < n)
            out.try_emplace(i, why);
    };
    if (changes && !x.motion.empty())
        return motionSamples(x, a, b, n);
    int uniform = n;
    for (int k = 1; k < uniform - 1; k++) {
        auto t = x.time(a) + (x.time(b) - x.time(a)) * k / (uniform - 1);
        int i = int(upper_bound(x.frames.begin() + a, x.frames.begin() + b + 1, t + x.frames[0].seconds(),
                                [](double t, Stamp s) { return t < s.seconds(); }) -
                    x.frames.begin()) -
                1;
        add(i, "uniform");
    }
    if (b - a + 1 <= n)
        for (int i = a; i <= b; i++)
            add(i, "uniform");
    return out;
}
Job::Job(Options o, Path p) : opts(o), source(fs::absolute(p).lexically_normal()) {
    identity = fingerprint(source);
}
Movie &Job::movie() {
    if (!video)
        video = make_unique<Movie>(source);
    return *video;
}
void Job::validate() const {
    if (fingerprint(source) != identity)
        fail(3, "source_changed", "処理中に入力が変わりました", "変更後のファイルで再実行してください");
}
void Job::index(bool motion) {
    Timer time;
    DB db;
    auto rows = db.query("SELECT sha FROM files WHERE id=?", identity);
    bool fresh = opts.refresh || rows.empty();
    future<string> sha;

    // Serialize scans, including the first import, by file identity.
    Lock input(support() / "locks" / ("input-" + identity));
    if (fresh && !opts.refresh) {
        rows = db.query("SELECT sha FROM files WHERE id=?", identity);
        fresh = rows.empty();
    }
    auto scan = [&] {
        bool tracking = opts.track || (opts.fast && opts.cmd == "verify");
        if (tracking)
            stream = make_shared<tracking::Stream>();
        bool collect = motion && !tracking && (opts.cmd == "analyze" || opts.cmd == "verify");
        return movie().scan(motion, collect ? &thumbnails : nullptr, stream.get());
    };
    if (fresh) {
        sha = async(launch::async, hashFile, source);
        idx = scan();
        key = sha.get();
        validate();
        db.query("INSERT OR REPLACE INTO files VALUES(?,?)", identity, key);
    } else
        key = rows.front();
    key = digest("index-v4/" + key);
    lock = make_unique<Lock>(support() / "locks" / key);
    root = cache() / key;
    if (fs::is_symlink(root))
        fail(6, "cache_path", "キャッシュのリンクは使用できません");
    mkdirs(root);
    if (!fs::exists(root / ".owned"))
        atomicWrite(root / ".owned", key);
    if (!opts.out.empty()) {
        auto relative =
            fs::weakly_canonical(fs::absolute(opts.out)).lexically_relative(fs::weakly_canonical(cache()));
        if (!relative.empty() && *relative.begin() != "..")
            fail(2, "managed_output", "管理キャッシュ外を --out に指定してください");
    }
    dir = opts.out.empty() ? root : uniqueDir(opts.out);
    if (!opts.out.empty() && !getenv("TAKECHECK_BENCH_RUN"))
        recordOutput(dir);
    auto path = root / "index.json", signals = root / "motion.json";
    if (!fresh) {
        try {
            auto j = readJson(path);
            if (j.is_object() && j["sha"] == digest(j["index"].dump())) {
                const auto &data = j.at("index");
                data.at("frames").get_to(idx.frames);
                data.at("decoder").get_to(idx.decoder);
                if (motion && data.contains("motion_sha") && data.contains("regions_v2") &&
                    data.at("regions_v2").is_array() && !fs::is_symlink(signals) &&
                    fs::is_regular_file(signals)) {
                    auto bytes = readFile(signals, 6);
                    if (data["motion_sha"] == digest(bytes)) {
                        auto values = J::parse(bytes);
                        idx.motion = std::move(values.get_ref<J::array_t &>());
                        idx.regions = data.at("regions_v2");
                    }
                }
                hit = idx.size() > 0 && (!motion || idx.motion.size() == idx.frames.size());
            }
        } catch (const J::exception &) {
        }
        if (!hit)
            idx = scan();
    }
    if (!hit) {
        validate();
        J data = {{"frames", idx.frames}, {"decoder", idx.decoder}};
        if (motion) {
            J values(std::move(idx.motion));
            auto bytes = values.dump();
            idx.motion = std::move(values.get_ref<J::array_t &>());
            atomicWrite(signals, bytes);
            data["motion_sha"] = digest(bytes);
            data["regions_v2"] = idx.regions;
        }
        auto hash = digest(data.dump());
        J record;
        record["index"] = std::move(data);
        record["sha"] = hash;
        atomicWrite(path, record.dump());
    }
    if (idx.decoder == "software")
        warnings.push_back("VideoToolbox software decode");
    for (int i = 1; i < idx.size(); ++i)
        if (idx.time(i) == idx.time(i - 1)) {
            warnings.push_back("duplicate PTS: time selects last frame");
            break;
        }
    fs::last_write_time(root, fs::file_time_type::clock::now());
    if (motion)
        timings["regions_ms"] = idx.regionMs;
    timings["index_ms"] = time.ms();
}
Path Job::file(int i, string ext) const {
    char name[40];
    snprintf(name, sizeof name, "f%06d", i);
    return dir / (name + ext);
}
J Job::frame(int i, string ext) const {
    auto f = idx.ref(i);
    f["path"] = file(i, ext).string();
    return f;
}
bool Job::render(set<int> frames, int edge) {
    Timer t;
    auto ext = edge ? ".jpg" : ".png";
    bool evidence = opts.cmd == "verify" && !edge && dir != root;
    auto target = [&](int i) {
        auto path = file(i, ext);
        return evidence ? root / path.filename() : path;
    };
    set<int> exports;
    if (evidence)
        exports = frames;
    if (!opts.refresh)
        erase_if(frames, [&](int i) { return validImage(target(i)); });
    if (edge == 448 && opts.cmd == "describe" && !thumbnails.empty()) {
        erase_if(frames, [&](int i) {
            auto it = thumbnails.find(i);
            if (it == thumbnails.end())
                return false;
            save(it->second, target(i));
            cacheChanged = true;
            return true;
        });
    }
    if (!frames.empty()) {
        movie().extract(
            idx, frames, edge, [&](int i, const Image &img) { save(img, target(i)); },
            OutputOrder::Independent);
        if (dir == root || evidence)
            cacheChanged = true;
    }
    for (int i : exports)
        exportFile(target(i), file(i, ext));
    timings["extract_ms"] = t.ms();
    return frames.empty();
}
J Job::sheet() {
    Timer t;
    auto selected = select(idx, 0, idx.size() - 1, 12, false);
    set<int> ids;
    J cells = J::array();
    for (auto [i, why] : selected) {
        ids.insert(i);
        cells.push_back(idx.ref(i));
    }
    Path p = root / "overview.jpg";
    bool cached = !opts.refresh && validImage(p) && readJson(root / "cells.json") == cells;
    if (!cached) {
        if (thumbnails.empty()) {
            for (int i : ids)
                thumbnails.try_emplace(i);
            movie().extract(
                idx, ids, 384, [&](int i, Image &&img) { thumbnails.at(i) = std::move(img); },
                OutputOrder::Independent);
        }
        save(overview(thumbnails, idx), p);
        atomicWrite(root / "cells.json", cells.dump());
        cacheChanged = true;
    }
    if (dir != root) {
        exportFile(p, dir / "overview.jpg");
        atomicWrite(dir / "cells.json", cells.dump());
        p = dir / "overview.jpg";
    }
    timings["overview_ms"] = t.ms();
    return {{"path", p.string()}, {"cells", cells}, {"cache_hit", cached}};
}
static int number(string s, int count) {
    int n = 0;
    auto r = from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != errc() || r.ptr != s.data() + s.size() || n < 0 || n >= count)
        fail(2, "frame_out_of_range", "表示順番号が不正です",
             "0〜" + to_string(count - 1) + " を指定してください");
    return n;
}
pair<int, int> Index::range(const string &r) const {

    auto sep = r.find(':');
    if (sep == string::npos)
        fail(2, "range", "--range 開始:終了 が必要です");
    int a = number(r.substr(0, sep), size()), b = number(r.substr(sep + 1), size());
    if (b < a || b - a >= 240)
        fail(2, "range", "範囲は昇順、最大240枚です",
             to_string(a) + ":" + to_string(min(a + 239, b)) + " などに分割してください");
    return {a, b};
}
J Job::run() {
    auto cmd = opts.cmd;
    auto args = opts.args;
    if (cmd == "info")
        return movie().info;
    index(cmd == "keyframes" || (cmd == "scan" && opts.range.empty()));
    auto num = [&](string s) { return number(s, idx.size()); };
    J j = {{"source", source.string()},
           {"index_hit", hit},
           {"decoder", idx.decoder},
           {"frame_count", idx.size()},
           {"duration_s", idx.end(idx.size() - 1)}};
    if (cmd == "overview")
        j.update(sheet());
    else if (cmd == "frame") {
        int i = opts.time.empty() ? num(args.at(1)) : idx.atTime(opts.time);
        j["cache_hit"] = render({i});
        j.update(frame(i));
    } else if (cmd == "frames") {
        auto [a, b] = idx.range(opts.range);
        set<int> ids;
        for (int i = a; i <= b; i++) {
            ids.insert(i);
            j["frames"].push_back(frame(i));
        }
        j["cache_hit"] = render(ids);
    } else if (cmd == "keyframes") {
        set<int> ids;
        for (auto [i, why] : select(idx, 0, idx.size() - 1, 12, true)) {
            ids.insert(i);
            J f = frame(i, ".jpg");
            f["reason"] = why;
            j["frames"].push_back(f);
        }
        j["cache_hit"] = render(ids, 448);
    } else if (cmd == "diff") {
        int a = num(args.at(1)), b = num(args.at(2));
        map<int, Image> imgs;
        movie().extract(idx, {a, b}, 0, [&](int i, Image &&img) {
            save(img, file(i));
            imgs[i] = std::move(img);
        });
        j.update(difference(imgs[a], imgs[b], dir / (to_string(a) + "-" + to_string(b))));
        j["frames"] = {frame(a), frame(b)};
    } else if (cmd == "scan" && !opts.range.empty()) {
        auto [first, last] = idx.range(opts.range);
        auto sequence = trajectory::inspect(*this, first, last);
        auto path = dir / ("motion-" + to_string(first) + "-" + to_string(last) + ".json");
        j["interval_s"] = {idx.time(first), idx.end(last)};
        j["motion"] = sequence.signals;
        j["keyframes"] = sequence.ids;
        j["summary"] = sequence.measured.empty() ? sequence.local : sequence.measured;
        if (j["summary"] == "")
            j["summary"] = sequence.signals["abrupt_changes"].empty()
                               ? "移動方向を特定できません"
                               : "明るさや色が大きく変わります。移動方向は特定できません";
        j["path"] = path.string();
        atomicWrite(path, sequence.signals.dump());
        cacheChanged = true;
    } else if (cmd == "scan") {
        if (dir != root)
            exportFile(root / "motion.json", dir / "motion.json");
        j["path"] = (dir / "motion.json").string();
        if (opts.track)
            j.update(tracking::run(*this));
        else
            j["regions"] = idx.regions;
    }
    if (video && video->info.contains("decoder")) {
        for (auto k : {"decode_ms", "convert_ms", "output_ms"})
            timings[k] = video->info[k];
        j["decoder"] = video->info["decoder"];
        j["seek_fallback"] = video->info.value("seek_fallback", false);
        if (j["decoder"] == "software")
            warnings.push_back("VideoToolbox software decode");
    }
    validate();
    j["timings"] = timings;
    if (!hit || cacheChanged || (dir == root && cmd == "diff"))
        trimCache();
    return j;
}

void trimCache() {
    // Keep active outputs protected by the caller's lock. Evict inactive
    // entries only, using the same per-content lock as readers.
    error_code ec;
    uint64_t bytes = 0;
    uint64_t limit = 5000000000ULL;
    if (auto v = getenv("TAKECHECK_CACHE_BYTES")) {
        uint64_t cap;
        if (from_chars(v, v + strlen(v), cap).ec == errc())
            limit = min(cap, limit);
    }
    for (auto &f : fs::directory_iterator(cache(), ec)) {
        if (f.is_directory(ec) && !f.is_symlink(ec) && fs::exists(f.path() / ".owned", ec))
            bytes += usage(f);
        if (bytes > limit) {
            storage(true);
            break;
        }
    }
}
