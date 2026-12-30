#pragma once
#include "pose.hpp"
#include "trajectory.hpp"
#include "verdict.hpp"

namespace vertical {
// Restrict this path to a single observable change. In particular, a
// lower face does not establish sitting, kneeling, or a sequence of acts.
struct Request {
    bool body;
    int side = 0;
    string surface;
};
inline optional<Request> parse(const J &c) {
    if (!c.at("target").is_string() || c.at("target").get_ref<const string &>().empty() || !c.at("order").is_null() ||
        c.at("negative") == true || c.at("camera") == true || !c.at("specified_times").empty() ||
        containsAny(c.at("target"), {"最後", "冒頭", "最初", "途中", "半に", "の後", "の前"}))
        return nullopt;
    string action = c.at("action");
    if (action == "身を沈める" || action == "身をかがめる" || action == "姿勢を低くする" ||
        action == "頭を下げる" || action == "身を低くする" || action == "体を沈める")
        return Request{true, 0, {}};
    int side = 0;
    for (string prefix : {"画面左の", "画面右の", "画面中央の"})
        if (action.starts_with(prefix)) {
            side = prefix == "画面左の" ? -1 : prefix == "画面右の" ? 1 : 2;
            action.erase(0, prefix.size());
            break;
        }
    for (string surface : {"地面", "床"})
        if (action == surface + "に落ちる" || action == surface + "へ落ちる" ||
            action == surface + "に落下する")
            return Request{false, side, surface};
    return nullopt;
}
// Examine a bounded neighbourhood in presentation order. Do not use an
// earlier scene as a background plate, or bridge a missing timestamp.
inline set<int> window(const Index &x, int anchor, double before, double after) {
    auto split = [&](int n) {
        return changeScore(x, n) > .16 || x.time(n) > x.end(n - 1) + 1e-6 || x.time(n) <= x.time(n - 1);
    };
    int a = anchor, b = anchor;
    while (a > 0 && x.time(anchor) - x.time(a - 1) <= before && !split(a))
        --a;
    while (b + 1 < x.size() && x.time(b + 1) - x.time(anchor) <= after && !split(b + 1))
        ++b;
    set<int> ids;
    if (b - a < 40)
        for (int n = a; n <= b; ++n)
            ids.insert(n);
    return ids;
}
inline bool still(const J &m) {
    return m.contains("dy") && m.at("dy").is_number() && abs(m.at("dy").get<double>()) < .65 &&
           abs(m.at("dx").get<double>()) < .65 && abs(m.at("scale").get<double>() - 1) < .012 &&
           abs(m.at("rotation_deg").get<double>()) < 1.;
}
// Vision face coordinates have their origin at the lower left. A second
// face provides a reference when the perimeter is obscured. Reject similar
// displacement of both faces, crossings and changes of apparent size.
inline bool linkedHeights(const Index &x, const pose::Sample &a, const pose::Sample &b, size_t k) {
    if (a.faces.size() != 2)
        return pose::linked(x, a, b, k);
    if (b.faces.size() != 2 || changeScore(x, b.frame) > .16 || x.time(b.frame) > x.end(a.frame) + 1e-6)
        return false;
    // Profiles can overlap horizontally while the faces are separated
    // diagonally. Both detections must be mutual nearest neighbours.
    auto distance = [](auto u, auto v) {
        return hypot((u.x - v.x) / min(u.width, v.width), (u.y - v.y) / min(u.height, v.height));
    };
    for (int i : {0, 1}) {
        auto &u = a.faces[i], &v = b.faces[i];
        double step = distance(u, v);
        if (step > .55 || abs(v.height / u.height - 1) > .25 ||
            1.6 * step >= min(distance(u, b.faces[1 - i]), distance(v, a.faces[1 - i])))
            return false;
    }
    return distance(a.faces[0], a.faces[1]) > .92 && distance(b.faces[0], b.faces[1]) > .92;
}
inline optional<pose::Evidence> lowering(const Index &x, const vector<pose::Sample> &s) {
    optional<pose::Evidence> best;
    double score = .09;
    for (int i = 0; i + 2 < int(s.size()); ++i)
        for (size_t k = 0; k < s[i].faces.size(); ++k) {
            auto &first = s[i].faces[k];
            int steps = 0;
            for (int j = i + 1; j < int(s.size()); ++j) {
                auto &a = s[j - 1], &b = s[j];
                if (a.frame + 1 != b.frame || !linkedHeights(x, a, b, k))
                    break;
                auto &f = b.faces[k];
                double dy = a.faces[k].y - f.y;
                if (dy < -.025 || abs(f.height / first.height - 1) > .25)
                    break;
                double drop = first.y - f.y;
                if (b.faces.size() == 1) {
                    if (!still(x.motion[b.frame]))
                        break;
                } else {
                    double other = s[i].faces[1 - k].y - b.faces[1 - k].y;
                    if (abs(other) > .055 || abs(first.x - f.x) > .14)
                        break;
                    drop -= max(0., other);
                }
                steps += dy > .012;
                if (steps >= 2 && drop > score && drop > first.height * .28) {
                    score = drop;
                    best = pose::Evidence{i, j, k};
                }
            }
        }
    return best;
}

struct Front {
    double x, y, area;
};
// Estimate the advancing edge relative to a stationary background.
// Use a quantile so a few moving pixels below the object do not count.
inline optional<Front> measure(const trajectory::View &base, const trajectory::View &frame) {
    constexpr int w = trajectory::width, h = trajectory::height;
    array<int, h> rows{};
    int n = 0, sum = 0, squares = 0;
    for (int i = 0; i < w * h; ++i)
        if (abs(int(base.luma[i]) - frame.luma[i]) > 60) {
            ++rows[i / w];
            ++n;
            sum += i % w;
            squares += (i % w) * (i % w);
        }
    if (n < .035 * w * h || n > .45 * w * h)
        return nullopt;
    double x = double(sum) / n;
    if (double(squares) / n - x * x > pow(.18 * w, 2))
        return nullopt;
    int y = 0, count = int(.85 * n);
    while (count > 0)
        count -= rows[y++];
    return Front{(x + .5) / w, double(y) / h, double(n) / (w * h)};
}
struct Landing {
    int begin, contact, end, side;
};
inline optional<Landing> landing(span<const optional<Front>> path) {
    int a = 0, n = int(path.size());
    while (a < n && !path[a])
        ++a;
    if (a + 4 >= n || path[a]->y > .5)
        return nullopt;
    int steps = 0;
    for (int i = a + 1; i < n; ++i) {
        if (!path[i] || abs(path[i]->x - path[a]->x) > .12 ||
            path[i]->area < .72 * path[i - 1]->area)
            break;
        double dy = path[i]->y - path[i - 1]->y;
        if (dy < -.045 || dy > .32)
            break;
        steps += dy > .045;
        if (steps < 2 || path[i]->y - path[a]->y < .23 || path[i]->y < .55 ||
            i + 2 >= n || !path[i + 1] || !path[i + 2])
            continue;
        auto stable = [&](const Front &f) {
            return abs(f.y - path[i]->y) < .045 && abs(f.x - path[i]->x) < .055 &&
                   abs(f.area / path[i]->area - 1) < .24;
        };
        if (stable(*path[i + 1]) && stable(*path[i + 2])) {
            double x = path[i]->x;
            return Landing{a, i, i + 2, x < .37 ? -1 : x > .63 ? 1 : 2};
        }
    }
    return nullopt;
}
} // namespace vertical
