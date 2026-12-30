#pragma once
#include "tracking.hpp"
#include "transition.hpp"

namespace gait {
using tracking::Point;
struct Sample {
    int frame, id;
    Point hip, left, right;
};
inline Sample read(const J &row) {
    Sample s{row.at("frame"), 0, {}, {}, {}};
    if (!row.at("ok").get<bool>() || row.at("bodies").size() != 1)
        return s;
    auto &body = row.at("bodies")[0], &points = body.at("points");
    auto point = [&](const string &key) -> Point {
        if (!points.contains(key))
            return {};
        auto &p = points.at(key);
        return {p[0], p[1], p[2]};
    };
    s.hip = point("root");
    if (!s.hip) {
        auto a = point("left_hip"), b = point("right_hip");
        if (a && b)
            s.hip = {(a.x + b.x) / 2, (a.y + b.y) / 2, min(a.confidence, b.confidence)};
    }
    s.left = point("left_ankle");
    s.right = point("right_ankle");
    if (s.hip && s.left && s.right && min(s.left.y, s.right.y) - s.hip.y >= .1 &&
        max(s.left.y, s.right.y) < .99)
        s.id = body.at("track");
    return s;
}
// Only use stationary backgrounds. Accumulate small pans as well as
// vetoing individual unstable estimates. Motion is in thumbnail pixels.
inline bool stationary(const Index &x, int a, int b) {
    double dx = 0, dy = 0, zoom = 1, angle = 0;
    for (int n = a + 1; n <= b; ++n) {
        auto &m = x.motion[n];
        if (transition::split(x, n) || !m.contains("reason") || !m.at("reason").is_null() ||
            m.at("points") < 6 || !m.at("dx").is_number())
            return false;
        dx += m.at("dx").get<double>();
        dy += m.at("dy").get<double>();
        zoom *= m.at("scale").get<double>();
        angle += m.at("rotation_deg").get<double>();
        if (hypot(dx, dy) > .85 || abs(zoom - 1) > .015 || abs(angle) > 1.)
            return false;
    }
    return true;
}
struct Evidence {
    int first, pivot, last;
    double stillSeconds, travel;
};
// Evaluate a start in reverse. Require alternating foot motion and
// advancing hips followed by a stable interval, all on one track.
inline optional<Evidence> find(const Index &x, const vector<Sample> &s, bool start, int direction) {
    for (int k = 2; k + 2 < int(s.size()); ++k) {
        auto at = [&](int delta) -> const Sample & { return s[k + (start ? -delta : delta)]; };
        auto &a = at(-2), &b = at(-1), &c = at(0), &d = at(1), &e = at(2);
        if (!c.id || a.id != c.id || b.id != c.id || d.id != c.id || e.id != c.id)
            continue;
        double still = abs(x.time(e.frame) - x.time(c.frame));
        double moving = abs(x.time(c.frame) - x.time(a.frame));
        if (still < .50 || moving < .40)
            continue;
        bool linked = true;
        for (int j = k - 2; j < k + 2; ++j)
            linked &= tracking::continuous(x, s[j].frame, s[j + 1].frame);
        if (!linked || !stationary(x, s[k - 2].frame, s[k + 2].frame))
            continue;
        double leg = (c.left.y + c.right.y) / 2 - c.hip.y;
        double travel = distance(a.hip, c.hip);
        auto stride = [&](const Sample &u, const Sample &v) {
            return distance(u.left, v.left) - distance(u.right, v.right);
        };
        double first = stride(a, b), second = stride(b, c);
        if (first * second >= 0 || min(abs(first), abs(second)) < .08 * leg ||
            travel < .15 * leg || travel > .95 * leg ||
            distance(a.hip, b.hip) + distance(b.hip, c.hip) > 1.35 * travel ||
            (direction && direction * (start ? -1 : 1) * (c.hip.x - a.hip.x) < .12 * leg))
            continue;
        auto drift = [&](const Sample &p) {
            return max({distance(p.left, c.left), distance(p.right, c.right), distance(p.hip, c.hip)});
        };
        if (max(drift(d), drift(e)) < min(.07 * leg, .30 * travel * still / moving))
            return Evidence{s[k - 2].frame, c.frame, s[k + 2].frame, still, travel};
    }
    return nullopt;
}
// A cropped take may show a slowdown in screen space. This locates
// an interval to inspect, never evidence of foot contact or a verdict.
inline optional<Evidence> screenHint(const Index &x, const vector<pose::Sample> &poses,
                                     transition::Shot range, bool start, int direction) {
    optional<Evidence> best;
    double score = .07;
    for (int i = 4; i + 4 < int(poses.size()); ++i) {
        auto at = [&](int dt) -> const pose::Sample & { return poses[i + (start ? -dt : dt)]; };
        if (!range.contains(at(-4).frame) || !range.contains(at(4).frame))
            continue;
        bool valid = true;
        for (int j = i - 4; j < i + 4; ++j)
            valid &= poses[j].faces.size() == 1 && pose::linked(x, poses[j], poses[j + 1], 0);
        if (!valid)
            continue;
        auto pos = [&](int dt) { return at(dt).faces[0].x; };
        double dx = pos(0) - pos(-4);
        double still = abs(x.time(at(4).frame) - x.time(at(0).frame));
        if (still < .8 || (direction && direction * (start ? -dx : dx) <= 0))
            continue;
        double drift = 0, path = 0;
        for (int j = 1; j <= 4; ++j) {
            drift = max(drift, abs(pos(j) - pos(0)));
            path += abs(pos(1 - j) - pos(-j));
        }
        if (path <= 1.25 * abs(dx) && drift < .035 && abs(dx) - drift > score) {
            score = abs(dx) - drift;
            best = Evidence{poses[i - 4].frame, at(0).frame, poses[i + 4].frame, still, abs(dx)};
        }
    }
    return best;
}
} // namespace gait
