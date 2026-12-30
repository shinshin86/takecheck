#include "take.hpp"
#include "tracking.hpp"
#include <sys/stat.h>
#include <mach-o/dyld.h>
const char *usageText = R"(takecheck doctor | info VIDEO | overview VIDEO | keyframes VIDEO | scan VIDEO [--range FIRST:LAST | --track]
takecheck frame VIDEO NUMBER | frame VIDEO --time SECONDS
takecheck frames VIDEO --range FIRST:LAST | diff VIDEO A B
takecheck cache stats|prune | bench DIR_OR_VIDEO [--prompt FILE]
takecheck model install | daemon start|status|stop
takecheck describe VIDEO --time SECONDS | describe VIDEO --range FIRST:LAST
takecheck analyze VIDEO [--fast | --track] | verify VIDEO_OR_DIR --prompt FILE [--fast | --auto]
Options: --json --out DIR --refresh --help
)";
J response(string cmd, J data, const vector<string> &warnings, const Error *e) {
    return {
        {"schema_version", 1},
        {"command", cmd},
        {"ok", !e},
        {"data", data},
        {"warnings", warnings},
        {"error", e ? J{{"code", e->code}, {"message", e->message}, {"recovery", e->recovery}} : J(nullptr)}};
}
static void parse(Options &o, int argc, char **argv) {
    set<string> seen;
    for (int i = 1; i < argc; i++) {
        string s = argv[i];
        auto next = [&]() -> string {
            if (++i >= argc || !*argv[i] || string(argv[i]).starts_with("--"))
                fail(2, "arguments", "オプションに値が必要です");
            return argv[i];
        };
        if (s.starts_with("--") && !seen.insert(s).second)
            fail(2, "arguments", "オプションが重複しています");
        if (s == "--help" || s == "-h")
            o.help = true;
        else if (s == "--json")
            o.json = true;
        else if (s == "--fast")
            o.fast = true;
        else if (s == "--auto")
            o.automatic = true;
        else if (s == "--track")
            o.track = true;
        else if (s == "--refresh")
            o.refresh = true;
        else if (s == "--out")
            o.out = next();
        else if (s == "--time")
            o.time = next();
        else if (s == "--range")
            o.range = next();
        else if (s == "--prompt")
            o.prompt = next();
        else if (s.starts_with("--"))
            fail(2, "arguments", "未知のオプションです");
        else if (o.cmd.empty())
            o.cmd = s;
        else if ((o.cmd == "cache" || o.cmd == "daemon" || o.cmd == "model") && o.sub.empty())
            o.sub = s;
        else
            o.args.push_back(s);
    }
    if (o.help || argc == 1) {
        o.help = true;
        return;
    }
    map<string, int> arity = {{"doctor", 0},   {"info", 1},     {"frame", o.time.empty() ? 2 : 1},
                              {"frames", 1},   {"overview", 1}, {"keyframes", 1},
                              {"scan", 1},     {"diff", 3},     {"cache", 0},
                              {"bench", 1},    {"model", 0},    {"daemon", 0},
                              {"describe", 1}, {"analyze", 1},  {"verify", 1}};
    if ((o.automatic && (o.cmd != "verify" || o.fast)) ||
        (o.track && ((o.cmd != "scan" && o.cmd != "analyze") || !o.range.empty() || o.fast)) ||
        (o.fast && o.cmd != "analyze" && o.cmd != "verify") || !arity.contains(o.cmd) ||
        int(o.args.size()) != arity.at(o.cmd) ||
        (!o.time.empty() && o.cmd != "frame" && o.cmd != "describe") ||
        (o.cmd != "scan" && (o.cmd == "frames" || (o.cmd == "describe" && o.time.empty())) != !o.range.empty()) ||
        (o.cmd != "bench" && (o.cmd == "verify") != !o.prompt.empty()))
        fail(2, "arguments", "コマンドまたは引数が不正です");
    if (o.automatic)
        o.fast = true;
    if (o.cmd == "cache" && o.sub != "stats" && o.sub != "prune")
        fail(2, "arguments", "stats または prune を指定してください");
    for (auto &s : o.args)
        if (s.find("://") != string::npos)
            fail(2, "local_only", "ローカルパスを指定してください");
}
int main(int argc, char **argv) {
    umask(0077);
    signal(SIGINT, [](int) { cancelled = 1; });
    signal(SIGPIPE, SIG_IGN);
    char binary[PATH_MAX];
    uint32_t len = sizeof binary;
    if (!_NSGetExecutablePath(binary, &len))
        executable = fs::canonical(binary);
    Options o;
    J data;
    vector<string> warnings;
    optional<Error> error;
    try {
        if (argc == 2 && string(argv[1]) == "_vision_probe")
            return tracking::detector()(Image(640, 360)).ok ? 0 : 1;
#ifdef TAKECHECK_AI
        if (argc == 2 && string(argv[1]) == "_worker")
            return serve();
#endif
        parse(o, argc, argv);
        if (o.help) {
            if (!o.json) {
                cout << usageText;
                return 0;
            }
            data = {{"help", usageText}};
        } else if (o.cmd == "bench")
            data = benchmark(o);
        else if (o.cmd == "doctor") {
            data = systemInfo();
            data["model"] = models();
        } else if (o.cmd == "model") {
            if (o.sub != "install")
                fail(2, "arguments", "model install");
            data = models(true);
        } else if (o.cmd == "daemon" || o.cmd == "describe" || o.cmd == "analyze" || o.cmd == "verify") {
#ifdef TAKECHECK_AI
            if (o.cmd == "daemon")
                data = daemon(o.sub);
            else
                data = ai(o, warnings, error);
#else
            fail(4, "model_disabled", "AI機能が無効です", "TAKECHECK_AI=ON で再ビルドしてください");
#endif
        } else if (o.cmd == "cache")
            data = storage(o.sub == "prune");
        else {
            Job job(o, o.args[0]);
            data = job.run();
            warnings = job.warnings;
        }
    } catch (const Error &e) {
        error = e;
    } catch (const fs::filesystem_error &e) {
        error = Error{6, "filesystem", e.code().message(), "ディスクと権限を確認してください"};
    } catch (const bad_alloc &) {
        error = Error{5, "memory", "メモリが不足しています", "他のアプリを閉じて再実行してください"};
    } catch (const exception &e) {
        error = Error{5, "internal", e.what(), "--refresh をお試しください"};
    }
    if (getenv("TAKECHECK_BENCH_RUN") && data.is_object())
        data["peak_footprint_bytes"] = peakFootprint();
    auto j = response(o.cmd, data, warnings, error ? &*error : nullptr);
    cout << j.dump(o.json ? -1 : 2, ' ', false, J::error_handler_t::replace) << '\n';
    return error ? error->status : 0;
}
