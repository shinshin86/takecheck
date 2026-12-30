#include "regions.hpp"
#include <algorithm>

namespace {
using namespace regions;

Index movie(int count = 32) {
    Index x;
    for (int i = 0; i < count; ++i) {
        x.frames.push_back({i, 15, 1, 15, i, 0});
        x.motion.push_back({{"luma_diff", .01}, {"color_diff", 0}, {"reason", nullptr},
                            {"dx", 0.}, {"dy", 0.}, {"rotation_deg", 0.}, {"scale", 1.}});
    }
    return x;
}
void stamp(Plane &p, int x, int y) {
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 12; ++j)
            p[(y + i) * width + x + j] = 185 + (i * 43 + j * 11 + i * j) % 60;
}

template <class Fn>
J track(const Index &x, Fn draw, Display display = {}) {
    Tracker tracker;
    for (int n = 0; n < x.size(); ++n) {
        Plane p{};
        p.fill(45);
        draw(p, n);
        tracker.push(x, n, p);
    }
    return tracker.finish(x, display);
}
void check(bool ok, string what) {
    if (!ok) {
        cerr << what << endl;
        exit(1);
    }
}

void motionTests() {
    auto x = movie();
    auto right = [](Plane &p, int n) { stamp(p, 8 + n, 20); };
    auto r = track(x, right);
    check(r.size() == 1 && r[0]["direction"] == "right", "translation");
    auto &s = r[0];
    auto &path = s["path"];
    check(path.size() >= 3 && path.size() <= 10 && path.front()[0] == 0 && path.back()[0] == 31 &&
          path.front()[1] == s["start"] && path.back()[1] == s["end"], "bounded path endpoints");
    for (size_t i = 1; i < path.size(); ++i)
        check(path[i - 1][0] < path[i][0], "chronological path");
    check(abs(s["screen_delta"][0].get<double>() - 31. / width) < .03, "translation distance");
    auto rotated = track(x, right, {{0, -1}, {1, 0}, {0, 1}});
    check(rotated.size() == 1 && rotated[0]["direction"] == "up" &&
          rotated[0]["path"].front()[1][1] > rotated[0]["path"].back()[1][1], "display orientation");
    auto slow = track(x, [](Plane &p, int n) { stamp(p, 10 + n / 3, 18); });
    check(slow.size() == 1 && slow[0]["direction"] == "right", "slow motion");
    auto two = track(x, [](Plane &p, int n) {
        stamp(p, 10 + n, 5);
        stamp(p, 70 - n, 37);
    });
    check(two.size() == 2 && two[0]["direction"] != two[1]["direction"], "opposing regions");
    auto back = track(x, [](Plane &p, int n) { stamp(p, 12 + min(n, 32 - n), 20); });
    check(back.size() == 2 && back[0]["direction"] == "right" && back[1]["direction"] == "left", "reversal");
    for (auto &m : x.motion)
        m["dx"] = 1.;
    auto background = [](Plane &p, int n) {
        for (int y = 0; y < height; ++y)
            for (int i = 0; i < width; ++i) {
                unsigned h = ((i - n + 64) * 172553u) ^ (y * 849121u);
                p[y * width + i] = 30 + ((h >> 7) & 63);
            }
    };
    check(track(x, [&](Plane &p, int n) { background(p, n); right(p, n); }).empty(), "camera translation");
    auto following = track(x, [&](Plane &p, int n) { background(p, n); stamp(p, 32, 20); });
    check(following.size() == 1 && following[0]["direction"] == "left" &&
          abs(following[0]["screen_delta"][0].get<double>()) < 1. / width, "camera follows subject");
    for (auto &m : x.motion)
        m["reason"] = "insufficient_background";
    auto unknown = track(x, right);
    check(unknown.size() == 1 && unknown[0]["relative_delta"].is_null(), "no background");
    auto faint = [&](Plane &p, int n) {
        background(p, n);
        for (auto &pixel : p)
            pixel = 40 + pixel / 3;
    };
    check(track(x, [&](Plane &p, int n) { faint(p, n); right(p, n); }).empty(), "faint background pan");
    auto relative = track(x, [&](Plane &p, int n) { faint(p, n); stamp(p, 24, 20); });
    check(relative.size() == 1 && relative[0]["direction"] == "left" &&
          !relative[0]["relative_delta"].is_null(), "perimeter fallback");
}

void boundaries() {
    auto x = movie(56);
    auto right = [](Plane &p, int n) { stamp(p, 8 + n, 20); };
    x.motion[16]["luma_diff"] = .4;
    for (int i = 36; i < x.size(); ++i)
        x.frames[i].pts += 4;
    auto r = track(x, right);
    check(r.size() == 3 && r[0]["frames"].back() < 16 && r[1]["frames"].front() >= 16 &&
          r[1]["frames"].back() < 36 && r[2]["frames"].front() >= 36, "cuts and missing timestamps");
    check(track(x, [](Plane &p, int n) { stamp(p, n < 16 ? 8 : 55, 17); }).empty(), "cut alone");
    check(track(movie(1), right).empty(), "single frame");
    auto variable = movie();
    for (int i = 0, pts = 0; i < variable.size(); ++i) {
        int duration = i % 2 == 0 ? 2 : 3;
        variable.frames[i] = {pts, 30, duration, 30, i, 0};
        pts += duration;
    }
    auto changing = track(variable, right);
    check(changing.size() == 1 && changing[0]["interval_s"].back() == variable.end(31), "variable frame rate");
    auto ramp = movie();
    for (auto &m : ramp.motion)
        m["reason"] = "insufficient_background";
    for (int i = 1; i < ramp.size(); ++i)
        if (i % 3 == 0) {
            ramp.motion[i]["luma_diff"] = .18;
            ramp.motion[i]["exposure_delta"] = (i / 3 % 2 ? -45. : 45.) / 255.;
        }
    auto flash = track(ramp, [&](Plane &p, int n) {
        right(p, n);
        if (n / 3 % 2)
            for (auto &y : p)
                y -= 45;
    });
    check(flash.size() == 1 && flash[0]["steps"] >= 28, "exposure and movement");
}

void decisions() {
    auto x = movie();
    x.regions = track(x, [](Plane &p, int n) { stamp(p, 10 + n, 18); });
    J c = {{"target", "箱"}, {"action", "右へ動く"}, {"order", nullptr}, {"negative", false},
           {"verdict", "review"}, {"frames", {0, 31}}, {"checked_frames", {0, 15, 31}},
           {"camera", false}, {"specified_times", J::array()}};
    auto agree = c;
    guard(x, agree);
    check(agree["verdict"] == "review" && agree.contains("motion_window"), "no automatic match");
    c["action"] = "左へ動く";
    c["verdict"] = "match";
    auto conflict = c;
    guard(x, conflict);
    check(conflict["verdict"] == "review" && conflict["refinement_skip"] == "direction_conflict", "veto");
    for (auto change : {J{{"negative", true}}, J{{"camera", true}}, J{{"specified_times", {1.}}},
                        J{{"action", "左に顔を向ける"}}, J{{"action", "左へ動くと止まる"}}}) {
        auto other = c;
        other.update(change);
        guard(x, other);
        check(other["verdict"] == "match", "unrelated condition");
    }
    x.motion[12]["luma_diff"] = .3;
    guard(x, c);
    check(c["verdict"] == "match", "unrelated shot");
}
} // namespace

int main() {
    motionTests();
    boundaries();
    decisions();
}
