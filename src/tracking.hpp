#pragma once
#include "pose.hpp"
#include <future>

namespace tracking {
struct Point {
    double x = 0, y = 0, confidence = 0;
    explicit operator bool() const { return confidence >= .45; }
};
inline double distance(Point a, Point b) {
    return hypot(a.x - b.x, a.y - b.y);
}
struct Subject {
    int id = 0;
    Point center;
    map<string, Point> joints;
    Point point(const string &key) const {
        auto it = joints.find(key);
        return it == joints.end() ? Point{} : it->second;
    }
};
struct Detection {
    bool ok = false;
    pose::Faces faces;
    vector<Subject> bodies, hands;
};
using Detector = function<Detection(const Image &)>;
Detector detector(bool cpuOnly = false);
J run(Job &job, vector<pose::Sample> *poses = nullptr, J *samples = nullptr);
// Decode each frame once. Keep at most one pending Vision request plus
// the small batch of thumbnails still owned by the hardware decoder.
struct Stream {
    set<int> ids;
    map<int, Detection> samples;
    bool failed = false;
    double setupMs = 0, firstMs = 0, detectionMs = 0;
    bool cpuFallback = false;
    Detector detect;
    future<void> pending;
    void begin(const Index &x);
    void push(int frame, Image image);
    void finish();
};

// IDs last only for an uninterrupted series of mutually unambiguous nearest
// neighbours. Never bridge a missing detection or guess between two close ones.
inline int nearest(Point p, const vector<Subject> &candidates, double limit) {
    double best = INFINITY, second = INFINITY;
    int pick = -1;
    for (size_t i = 0; i < candidates.size(); ++i) {
        double d = distance(p, candidates[i].center);
        if (d < best) {
            second = best;
            best = d;
            pick = int(i);
        } else
            second = min(second, d);
    }
    return best <= limit && second > 1.5 * best + .025 ? pick : -1;
}
inline void link(const vector<Subject> &before, vector<Subject> &now, int &serial, double limit) {
    for (size_t i = 0; i < now.size(); ++i) {
        int j = nearest(now[i].center, before, limit);
        if (j >= 0 && nearest(before[j].center, now, limit) == int(i))
            now[i].id = before[j].id;
        else
            now[i].id = ++serial;
    }
}
// The hand and body requests have independent result orders. A wrist
// association is eligible only if the two detectors agree in both directions.
using WristLinks = map<int, pair<int, string>>;
inline WristLinks wristLinks(const Detection &d) {
    vector<Subject> wrists, palms;
    vector<string> sides;
    for (const auto &s : d.bodies)
        for (string side : {"left", "right"})
            if (auto p = s.point(side + "_wrist")) {
                wrists.push_back({s.id, p, {}});
                sides.push_back(side);
            }
    for (const auto &h : d.hands)
        if (auto p = h.point("wrist"))
            palms.push_back({h.id, p, {}});
    WristLinks result;
    for (size_t i = 0; i < palms.size(); ++i) {
        int j = nearest(palms[i].center, wrists, .05);
        if (j >= 0 && nearest(wrists[j].center, palms, .05) == int(i))
            result[palms[i].id] = {wrists[j].id, sides[j]};
    }
    return result;
}
inline J stableWrists(const WristLinks &before, const WristLinks &now) {
    J pairs = J::array();
    for (auto &[hand, arm] : now)
        if (auto prev = before.find(hand); prev != before.end() && prev->second == arm)
            pairs.push_back({{"hand_track", hand}, {"body_track", arm.first}, {"side", arm.second}});
    return pairs;
}
inline bool continuous(const Index &x, int a, int b) {
    if (a < 0 || b <= a || x.time(b) <= x.time(a) || x.time(b) - x.time(a) > .5)
        return false;
    for (int i = a + 1; i <= b; ++i)
        if (x.time(i) > x.end(i - 1) + 1e-6 || changeScore(x, i) > cutThreshold)
            return false;
    return true;
}

// A visible body-relative change needs three observations. Reject a
// single-frame excursion or a reversal, and ignore common translation.
inline int wristShift(const Subject &a, const Subject &b, const Subject &c, const string &side) {
    if (a.id != b.id || b.id != c.id)
        return 0;
    array<double, 3> y;
    int i = 0;
    for (auto *s : {&a, &b, &c}) {
        auto wrist = s->point(side + "_wrist"), shoulder = s->point(side + "_shoulder");
        if (!wrist || !shoulder)
            return 0;
        y[i++] = wrist.y - shoulder.y;
    }
    double dy = y[2] - y[0];
    if (abs(dy) < .12 || min(y[0], y[2]) - .02 > y[1] || max(y[0], y[2]) + .02 < y[1] ||
        max(abs(y[1] - y[0]), abs(y[2] - y[1])) > .24)
        return 0;
    return dy > 0 ? 1 : -1;
}
inline int handReversal(const Subject &a, const Subject &b, const Subject &c) {
    if (a.id != b.id || b.id != c.id)
        return 0;
    // Demand agreement between wrist and palm. Finger extension alone
    // must not be presented as motion of the whole hand.
    int sign = 0;
    for (auto key : {"wrist", "index_mcp", "middle_mcp"}) {
        auto u = a.point(key), v = b.point(key), w = c.point(key);
        if (!u || !v || !w)
            return 0;
        double first = v.y - u.y, second = w.y - v.y;
        int dir = first > 0 ? 1 : -1;
        if ((sign && sign != dir) || first * second >= 0 ||
            min(abs(first), abs(second)) < .035 || max(abs(first), abs(second)) < .07)
            return 0;
        sign = dir;
    }
    return sign;
}
} // namespace tracking
