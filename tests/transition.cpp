#include "gait.hpp"

using transition::Kind;

static Index timeline() {
    Index x;
    for (int i = 0; i < 120; ++i) {
        x.frames.push_back({i, 25, 1, 25, i, 0});
        x.motion.push_back({{"luma_diff", .01}, {"color_diff", .01}, {"reason", nullptr},
                            {"dx", 0.}, {"dy", 0.}, {"scale", 1.}, {"rotation_deg", 0.}, {"points", 12}});
    }
    return x;
}
static int expressions() {
    Index x = timeline();
    x.motion[40]["luma_diff"] = .18;
    x.motion[80]["luma_diff"] = .10;
    auto r = transition::shot(x, {39, 40, 44, 81});
    auto ids = transition::sample(x, r, 6);
    if (r.begin != 40 || r.end != 79 || ids.size() != 6 || ids.front() != 40 || ids.back() != 79)
        return 1;
    J c = {{"quote", "人物が微笑む"}, {"target", "人物"}, {"action", "微笑む"}, {"verdict", "match"},
           {"frames", {35, 45}}, {"negative", false}, {"camera", false}, {"order", nullptr},
           {"specified_times", J::array()}};
    auto stable = c;
    stable["frames"] = {44, 48};
    transition::guard(x, c, false);
    transition::guard(x, stable, false);
    if (c["verdict"] != "review" || stable["verdict"] != "match")
        return 2;
    stable["quote"] = "人物が歩みを止める";
    transition::guard(x, stable, false);
    if (stable["verdict"] != "review" || !stable["temporal"].get<bool>() ||
        transition::kind("歩き始める") != Kind::Start || transition::kind("足を止める") != Kind::Stop ||
        transition::kind("歩き続ける") != Kind::Other || transition::kind("目を閉じる") != Kind::Other)
        return 3;
    vector<transition::EyeSample> s;
    for (int n : {12, 16, 20, 24, 28}) {
        double value = n < 20 ? .31 : .18;
        s.push_back({n, {{.5, .5, .2, .32, 8, 3}, value, value + .02}});
    }
    if (!transition::aperture(x, s, Kind::Narrow) || transition::aperture(x, s, Kind::Widen))
        return 4;
    for (auto &v : s)
        v.eyes.right = .3;
    if (transition::aperture(x, s, Kind::Narrow))
        return 5;
    for (auto &v : s)
        v.eyes.right = v.eyes.left = v.frame == 20 ? .14 : .30;
    if (transition::aperture(x, s, Kind::Narrow) || transition::aperture(x, s, Kind::Widen))
        return 6;
    for (auto &v : s)
        v.eyes.right = v.eyes.left = v.frame < 20 ? .17 : .32;
    if (!transition::aperture(x, s, Kind::Widen))
        return 7;
    x.motion[19]["luma_diff"] = .2;
    if (transition::aperture(x, s, Kind::Widen))
        return 8;
    x.motion[19]["luma_diff"] = 0.;
    x.frames[18].duration = 0;
    if (transition::aperture(x, s, Kind::Widen))
        return 31;
    x.frames[18].duration = 1;
    s[2].eyes = {};
    if (transition::aperture(x, s, Kind::Widen))
        return 9;
    return 0;
}
static int gaze() {
    Index x = timeline();
    transition::Eyes eyes{{.5, .5, .2, .3, -25, 2}, .30, .31, {.38, .65}, {.43, .64}};
    if (!transition::looking(eyes, -1, true) || transition::looking(eyes, 1, false))
        return 10;
    eyes.r.x = .67;
    if (transition::looking(eyes, -1, false))
        return 11;
    vector<pose::Sample> poses;
    for (double yaw : {-27, -33, 24, 32, -30, -26})
        poses.push_back({int(poses.size() * 8), {{.5, .5, .2, .3, yaw, 0}}});
    transition::Gaze g{-1, true, false, "人物"};
    auto ids = transition::gazeFrames(x, poses, g);
    if (ids.size() != 3 || ids[1] != 24 || !is_sorted(ids.begin(), ids.end()))
        return 12;
    x.motion[12]["luma_diff"] = .19;
    if (!transition::gazeFrames(x, poses, g).empty())
        return 13;
    return 0;
}
static int walking() {
    Index x = timeline();
    J row = {{"frame", 0}, {"ok", true},
             {"bodies", J::array({J{{"track", 1}, {"points", {{"root", {.5, .4, .9}},
                                                             {"left_ankle", {.4, .85, .9}},
                                                             {"right_ankle", {.6, .85, .9}}}}}})}};
    if (gait::read(row).id != 1)
        return 32;
    row["bodies"][0]["points"]["left_ankle"][2] = .2;
    if (gait::read(row).id)
        return 33;
    row["bodies"][0]["points"]["left_ankle"][2] = .9;
    auto second = row["bodies"][0];
    row["bodies"].push_back(second);
    if (gait::read(row).id)
        return 34;
    auto sample = [](int n, double hip, double left, double right) {
        return gait::Sample{n, 1, {hip, .5, 1}, {left, .85, 1}, {right, .85, 1}};
    };
    vector<gait::Sample> s{sample(0, .32, .30, .34), sample(8, .38, .42, .34), sample(16, .44, .42, .46),
                           sample(24, .45, .42, .46), sample(32, .44, .42, .46)};
    if (!gait::find(x, s, false, 1) || gait::find(x, s, true, 0) || gait::find(x, s, false, -1))
        return 20;
    auto bad = s;
    bad[4] = sample(32, .54, .56, .52);
    if (gait::find(x, bad, false, 0))
        return 21;
    bad = s;
    bad[1].id = 2;
    if (gait::find(x, bad, false, 0))
        return 22;
    bad[1].id = 0;
    if (gait::find(x, bad, false, 0))
        return 23;
    bad = s;
    bad[0] = sample(0, .44, .42, .46);
    bad[1] = sample(8, .44, .42, .46);
    if (gait::find(x, bad, false, 0))
        return 24;
    x.motion[12]["dx"] = 1.;
    if (gait::find(x, s, false, 0))
        return 25;
    x.motion[12]["dx"] = 0.;
    for (int i = 1; i < 33; ++i)
        x.motion[i]["dx"] = .05;
    if (gait::find(x, s, false, 0))
        return 35;
    x = timeline();
    x.motion[6]["luma_diff"] = .2;
    if (gait::find(x, s, false, 0))
        return 26;
    x.motion[6]["luma_diff"] = .01;
    reverse(s.begin(), s.end());
    for (auto &t : s)
        t.frame = 32 - t.frame;
    if (!gait::find(x, s, true, -1) || gait::find(x, s, true, 1))
        return 27;
    vector<pose::Sample> poses;
    for (int i = 0; i < 9; ++i)
        poses.push_back({8 * i, {{.7 - .05 * min(4, i), .5, .16, .28, 0, 0}}});
    auto hint = gait::screenHint(x, poses, {0, 64}, false, -1);
    if (!hint || hint->pivot != 32 || gait::screenHint(x, poses, {0, 30}, false, -1))
        return 28;
    return 0;
}
int main() {
    for (auto test : {expressions, gaze, walking})
        if (int result = test())
            return result;
    return 0;
}
