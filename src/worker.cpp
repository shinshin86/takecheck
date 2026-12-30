#include "take.hpp"
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
extern char **environ;
namespace {
struct FD {
    int fd;
    FD(int f) : fd(f) {}
    FD(const FD &) = delete;
    ~FD() {
        if (fd >= 0)
            close(fd);
    }
    operator int() const { return fd; }
};
[[noreturn]] void unavailable() {
    checkpoint();
    fail(5, "worker", "推論ワーカーと通信できません", "daemon status と doctor を確認してください");
}
sockaddr_un address() {
    auto dir = support() / "run";
    mkdirs(dir);
    struct stat st;
    if (lstat(dir.c_str(), &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || chmod(dir.c_str(), 0700))
        unavailable();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    a.sun_len = sizeof a;
    auto path = (dir / "worker.sock").string();
    if (path.size() >= sizeof a.sun_path)
        fail(6, "socket_path", "ソケットのパスが長すぎます", "TAKECHECK_HOME に短いパスを指定してください");
    strcpy(a.sun_path, path.c_str());
    return a;
}
void writeBytes(int fd, span<const uint8_t> bytes) {
    for (size_t n = 0; n < bytes.size();) {
        checkpoint();
        ssize_t sent = write(fd, bytes.data() + n, bytes.size() - n);
        if (sent <= 0)
            unavailable();
        n += sent;
    }
}
void sendAll(int fd, const J &message) {
    auto bytes = message.dump() + "\n";
    writeBytes(fd, {reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()});
}
// Acknowledging the header keeps binary pixels out of the JSON reader
// and prevents a client from blocking on a full socket while queued.
vector<uint8_t> receiveRgb(int fd, size_t count) {
    if (!count)
        return {};
    if (count > maxRgbBytes)
        unavailable();
    vector<uint8_t> bytes(count);
    sendAll(fd, {{"ready", count}});
    Timer t;
    for (size_t n = 0; n < count;) {
        checkpoint();
        pollfd p{fd, POLLIN, 0};
        if (t.ms() > 5000 || poll(&p, 1, 5000) <= 0)
            unavailable();
        ssize_t got = read(fd, bytes.data() + n, count - n);
        if (got <= 0)
            unavailable();
        n += got;
    }
    return bytes;
}
J receive(int fd, int seconds) {
    string bytes;
    char buf[8192];
    Timer t;
    while (bytes.size() < (4 << 20) && t.ms() < seconds * 1000.) {
        checkpoint();
        pollfd p{fd, POLLIN, 0};
        int rc = poll(&p, 1, 200);
        if (!rc)
            continue;
        if (rc < 0)
            unavailable();
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0)
            unavailable();
        bytes.append(buf, n);
        if (bytes.back() == '\n')
            return J::parse(bytes);
    }
    unavailable();
}
int dial() {
    auto a = address();
    FD fd(socket(AF_UNIX, SOCK_STREAM, 0));
    if (fd < 0 || connect(fd, (sockaddr *)&a, sizeof a))
        return -1;
    uid_t uid;
    gid_t gid;
    if (getpeereid(fd, &uid, &gid) || uid != getuid())
        unavailable();
    return dup(fd);
}
int launch() {
    Lock lock(support() / "run/start.lock");
    int active = dial();
    if (active >= 0)
        return active;
    if (!models()["verified"].get<bool>())
        fail(4, "model_missing", "固定モデルが未導入または破損しています", "takecheck model install");
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    for (int i = 0; i < 3; i++)
        posix_spawn_file_actions_addopen(&actions, i, "/dev/null", i ? O_WRONLY : O_RDONLY, 0);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT);
    string bin = executable.string(), cmd = "_worker";
    char *argv[] = {bin.data(), cmd.data(), nullptr};
    pid_t pid;
    int err = posix_spawn(&pid, bin.c_str(), &actions, &attr, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (err)
        unavailable();
    for (int i = 0; i < 300; i++) {
        if (waitpid(pid, nullptr, WNOHANG) > 0)
            unavailable();
        this_thread::sleep_for(chrono::milliseconds(10));
        int f = dial();
        if (f >= 0)
            return f;
    }
    unavailable();
}
} // namespace
J rpc(J req, span<const uint8_t> rgb) {
    string action = req.at("action");
    int f = dial();
    if (f < 0 && (action == "status" || action == "stop"))
        return {{"running", false}};
    FD client(f < 0 ? launch() : f);
    req["queued"] = Clock::now().time_since_epoch().count();
    if (!rgb.empty())
        req["rgb_bytes"] = rgb.size();
    sendAll(client, req);
    if (!rgb.empty()) {
        if (receive(client, 300).value("ready", size_t(0)) != rgb.size())
            unavailable();
        writeBytes(client, rgb);
    }
    auto r = receive(client, 300);
    if (r.contains("failure"))
        fail(r["status"], r["failure"], r["message"], r["recovery"]);
    return r;
}
J daemon(string action) {
    if (action != "start" && action != "status" && action != "stop")
        fail(2, "arguments", "start / status / stop を指定してください");
    return rpc({{"action", action}});
}
int serve() {
    Lock singleton(support() / "run/worker.lock", false);
    if (singleton.fd < 0)
        return 0;
    auto a = address();
    unlink(a.sun_path);
    FD server(socket(AF_UNIX, SOCK_STREAM, 0));
    if (::bind(server, (sockaddr *)&a, sizeof a) || chmod(a.sun_path, 0600) || listen(server, 32))
        unavailable();
    bool running = true, loaded = false;
    while (running) {
        pollfd p{server, POLLIN, 0};
        if (poll(&p, 1, 60000) <= 0)
            break;
        FD c(accept(server, nullptr, nullptr));
        if (c < 0)
            continue;
        uid_t uid;
        gid_t gid;
        if (getpeereid(c, &uid, &gid) || uid != getuid())
            continue;
        try {
            J req = receive(c, 5);
            string action = req.at("action");
            double queue =
                chrono::duration<double, milli>(
                    Clock::now() - Clock::time_point(Clock::duration(req.at("queued").get<int64_t>())))
                    .count();
            if (action == "stop") {
                unlink(a.sun_path);
                running = false;
                sendAll(c, {{"running", false}});
                break;
            }
            try {
                if (action != "infer" && action != "start" && action != "status")
                    unavailable();
                auto rgb = receiveRgb(c, req.value("rgb_bytes", size_t(0)));
                auto res = action == "status" && !loaded ? J{{"running", true}} : inference(req, rgb);
                loaded = loaded || action != "status";
                res["pid"] = getpid();
                res["queue_ms"] = queue;
                sendAll(c, res);
            } catch (const Error &e) {
                sendAll(c, {{"failure", e.code},
                            {"message", e.message},
                            {"recovery", e.recovery},
                            {"status", e.status}});
                if (!loaded)
                    running = false;
            }
        } catch (...) {
            continue;
        }
    }
    unlink(a.sun_path);
    return 0;
}
