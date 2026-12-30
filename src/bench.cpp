#include "take.hpp"
#include <sys/wait.h>
#include <spawn.h>
#include <unistd.h>
#include <sys/resource.h>
extern char **environ;
namespace {
void readable(const J &path) {
    ifstream file(path.get<string>(), ios::binary);
    if (!file || file.peek() == EOF)
        fail(6, "missing_output", "出力を開けません");
}
J sample(vector<string> args) {
    args.insert(args.begin(), executable.string());
    args.push_back("--json");
    vector<char *> argv;
    for (auto &s : args)
        argv.push_back(s.data());
    argv.push_back(nullptr);
    int io[2];
    if (pipe(io))
        fail(6, "pipe", "計測用パイプを作成できません");
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, io[1], 1);
    for (int fd : io)
        posix_spawn_file_actions_addclose(&actions, fd);
    pid_t pid;
    Timer timer;
    auto rc = posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(io[1]);
    if (rc) {
        close(io[0]);
        fail(6, "spawn", "計測用CLIを起動できません");
    }
    string data;
    char buffer[65536];
    while (true) {
        auto n = read(io[0], buffer, sizeof buffer);
        if (n <= 0)
            break;
        data.append(buffer, n);
    }
    close(io[0]);
    int status;
    rusage usage = {};
    if (wait4(pid, &status, 0, &usage) < 0)
        fail(6, "wait", "計測できません");
    checkpoint();
    auto result = J::parse(data, nullptr, false);
    if (!WIFEXITED(status) || WEXITSTATUS(status) || !result.is_object())
        return {{"ok", false}, {"error", result.is_object() ? result["error"] : J(nullptr)}};
    auto &d = result["data"];
    if (d.contains("path"))
        readable(d["path"]);
    if (d.contains("frames"))
        for (auto &f : d["frames"])
            readable(f["path"]);
    if (d.contains("artifacts"))
        for (auto &path : d["artifacts"])
            readable(path);
    if (d.contains("checks"))
        for (auto &c : d["checks"])
            for (auto &f : c["evidence"])
                readable(f["path"]);
    J j = {{"ok", true},
           {"ms", timer.ms()},
           {"peak_rss_bytes", usage.ru_maxrss},
           {"peak_footprint_bytes", d["peak_footprint_bytes"]}};
    for (auto k : {"calls", "cache_hit", "timings", "decoder", "verdict", "frame_count", "duration_s"})
        if (d.contains(k))
            j[k] = d[k];
    return j;
}
J scenario(vector<string> args, int runs = 20, bool warmup = true) {
    vector<double> times;
    map<string, vector<double>> phaseTimes;
    J rows = J::array();
    uint64_t peak = 0, worker = 0;
    for (int k = warmup ? -1 : 0; k < runs; k++) {
        checkpoint();
        J j = sample(args);
        if (k < 0)
            continue;
        if (j["ok"] == true) {
            times.push_back(j["ms"]);
            peak = max(peak, j["peak_footprint_bytes"].get<uint64_t>());
            if (j.contains("calls") && !j["calls"].empty()) {
                map<string, double> sums;
                for (auto &call : j["calls"]) {
                    worker = max(worker, call["resources"].value<uint64_t>("peak_footprint_bytes", 0));
                    for (auto &[key, value] : call.at("inference").items())
                        if (key.ends_with("_ms") && value.is_number())
                            sums[key] += value.get<double>();
                }
                for (auto &[key, value] : sums)
                    phaseTimes[key].push_back(value);
            }
        }
        rows.push_back(j);
    }
    sort(times.begin(), times.end());
    size_t n = times.size();
    J summary = {{"count", runs},
                 {"successful", n},
                 {"failure_rate", 1. - double(n) / runs},
                 {"cli_peak_bytes", peak},
                 {"worker_peak_bytes", worker},
                 {"samples", rows}};
    if (n) {
        summary["median_ms"] = (times[n / 2] + times[(n - 1) / 2]) / 2;
        summary["p95_ms"] = times[size_t(ceil(.95 * n)) - 1];
        summary["max_ms"] = times.back();
    }
    // Sum calls within a run before comparing runs of different lengths.
    for (auto &[key, samples] : phaseTimes) {
        sort(samples.begin(), samples.end());
        size_t m = samples.size();
        summary["inference"][key] = {{"runs", m},
                                     {"median", (samples[m / 2] + samples[(m - 1) / 2]) / 2},
                                     {"p95", samples[size_t(ceil(.95 * m)) - 1]}};
    }
    return summary;
}
} // namespace
J benchmark(Options o) {
    Path dir = fs::absolute(o.args[0]);
    Path source = fs::is_directory(dir) ? dir / "reference.mp4" : dir;
    auto meta = Movie(source).info;
    auto v = source.string();
    J j = {{"system", systemInfo()}, {"source", meta}, {"sha256", hashFile(source)}, {"models", models()}};
    j["system"].erase("free_bytes");
    auto temp = uniqueDir(support() / "bench-tmp");
    auto output = o.out.empty() ? uniqueDir(support() / "bench") : uniqueDir(o.out);
    if (!o.out.empty())
        recordOutput(output);
    setenv("TAKECHECK_BENCH_RUN", "1", 1);
    auto run = [&](string name, vector<string> args, int n = 20, bool warm = true) {
        cerr << "bench " << name << " (" << n << ")\n";
        j["cases"][name] = scenario(args, n, warm);
        atomicWrite(output / "bench.json", j.dump(2));
    };
    run("info", {"info", v});
    Job job(o, source);
    job.index(false);
    auto index = to_string(min(123, job.idx.size() - 1));
    job.lock.reset();
    run("frame_uncached", {"frame", v, index, "--out", temp.string()});
    fs::remove_all(temp);
    run("frame_cached", {"frame", v, index});
    run("overview", {"overview", v, "--refresh"});
    run("scan", {"scan", v, "--refresh"});
    run("scan_track", {"scan", v, "--track", "--refresh"}, 5);
    run("scan_range", {"scan", v, "--range", "0:" + to_string(min(31, job.idx.size() - 1)), "--refresh"});
#ifdef TAKECHECK_AI
    j["llama_commit"] = LLAMA_REV;
    if (!o.prompt.empty()) {
        if (!models()["verified"].get<bool>())
            fail(4, "model_missing", "AI計測にはモデルが必要です", "takecheck model install");
        if (daemon("status")["running"] == false)
            run("cold_analyze", {"analyze", v, "--refresh"}, 1, false);
        run("describe", {"describe", v, "--range", index + ":" + index, "--refresh"});
        run("describe_cached", {"describe", v, "--range", index + ":" + index});
        for (int length : {32, 120, 240}) {
            if (job.idx.size() < length)
                break;
            auto range = "0:" + to_string(length - 1);
            run("describe_" + to_string(length), {"describe", v, "--range", range, "--refresh"});
            run("describe_" + to_string(length) + "_cached", {"describe", v, "--range", range});
        }
        run("analyze_fast", {"analyze", v, "--fast", "--refresh"});
        run("analyze_track", {"analyze", v, "--track", "--refresh"}, 5);
        run("analyze", {"analyze", v, "--refresh"});
        run("verify", {"verify", v, "--prompt", o.prompt.string(), "--refresh"});
        run("verify_fast", {"verify", v, "--prompt", o.prompt.string(), "--fast", "--refresh"}, 5);
        run("verify_auto", {"verify", v, "--prompt", o.prompt.string(), "--auto", "--refresh"}, 5);
        run("verify_cached", {"verify", v, "--prompt", o.prompt.string()});
    }
#endif
    j["after"] = resources();
    j["path"] = (output / "bench.json").string();
    atomicWrite(output / "bench.json", j.dump(2));
    for (auto &c : j["cases"])
        c.erase("samples");
    return j;
}
