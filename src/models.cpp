#include "take.hpp"
#include "manifest.hpp"
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
static const J manifest = J::parse(manifestText);
Path modelFile(int i) {
    return support() / "models" / manifest["files"][i]["name"].get<string>();
}
static void download(string url, Path target) {
    vector<string> args = {
        "/usr/bin/curl",     "-q", "--proto",       "=https", "-fLsS",        "--retry", "3",
        "--connect-timeout", "20", "--speed-limit", "1024",   "--speed-time", "60",      "-o",
        target.string(),     url};
    vector<char *> argv;
    for (auto &a : args)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid;
    int status;
    if (posix_spawn(&pid, argv.front(), nullptr, nullptr, argv.data(), environ))
        fail(4, "download", "curlを起動できません");
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            fail(4, "download", "取得中にエラーが発生しました");
    }
    checkpoint();
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fail(4, "download", "モデルを取得できません", "接続を確認して model install を再実行してください");
}
J models(bool install) {
    Timer t;
    auto dir = support() / "models";
    auto stamp = dir / "manifest.json";
    unique_ptr<Lock> lock;
    if (install)
        lock = make_unique<Lock>(dir / "install.lock");
    auto saved = readJson(stamp);
    J files = J::array();
    bool all = true;
    for (int i = 0; i < 2; i++) {
        auto spec = manifest["files"][i];
        auto p = modelFile(i);
        auto expected = spec["sha256"].get<string>();
        auto size = spec["bytes"].get<uint64_t>();
        auto valid = [&]() {
            if (!fs::is_regular_file(p) || fs::file_size(p) != size)
                return false;
            if (saved.is_object() && saved["files"].is_array() && saved["files"].size() > size_t(i)) {
                auto &old = saved["files"][i];
                if (old.is_object() && old["sha256"] == expected && old["identity"] == fingerprint(p))
                    return true;
            }
            return hashFile(p) == expected;
        };
        bool ok = valid();
        if (!ok && install) {
            if (fs::space(dir).available < size + 100000000)
                fail(6, "capacity", "モデルの保存容量が足りません");
            string url = "https://huggingface.co/" + manifest["repository"].get<string>() + "/resolve/" +
                         manifest["revision"].get<string>() + "/" + p.filename().string();
            auto tmp = uniqueDir(dir);
            auto part = tmp / "model.part";
            try {
                download(url, part);
                if (fs::file_size(part) != size || hashFile(part) != expected)
                    fail(4, "checksum", "モデルのSHA-256が一致しません",
                         "model install を再実行してください");
                fs::rename(part, p);
                ok = true;
            } catch (...) {
                fs::remove_all(tmp);
                throw;
            }
            fs::remove(tmp);
        }
        spec["verified"] = ok;
        spec["present"] = fs::exists(p);
        if (ok)
            spec["identity"] = fingerprint(p);
        files.push_back(spec);
        all &= ok;
    }
    J j = manifest;
    j["files"] = files;
    j["verified"] = all;
    if (install)
        atomicWrite(stamp, j.dump(2));
    j["elapsed_ms"] = t.ms();
    return j;
}
