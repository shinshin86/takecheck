#pragma once
#include "refine.hpp"
#include "pose.hpp"

namespace transition {
// A change of subject can be much smaller than a full scene cut. Also
// reject isolated spikes relative to adjacent frames in low-contrast shots.
inline bool split(const Index &x, int n) {
    if (x.time(n) <= x.time(n - 1) || x.time(n) > x.end(n - 1) + 1e-6)
        return true;
    double score = changeScore(x, n);
    if (score > .16)
        return true;
    return score > .085 && n > 1 && n + 1 < x.size() &&
           score > 4 * max(changeScore(x, n - 1), changeScore(x, n + 1));
}
struct Shot {
    int begin, end;
    bool contains(int n) const { return n >= begin && n <= end; }
};
// Choose the shot with the most citations. A tie does not establish
// which person was meant, so subject verification is still required.
inline Shot shot(const Index &x, const vector<int> &refs) {
    int anchor = refs.empty() ? 0 : refs.front();
    size_t best = 0;
    Shot range{};
    for (size_t k = 0;;) {
        int a = anchor, b = anchor;
        while (a && !split(x, a))
            --a;
        while (b + 1 < x.size() && !split(x, b + 1))
            ++b;
        size_t first = k;
        while (k < refs.size() && refs[k] <= b)
            ++k;
        if (!first || k - first > best) {
            range = {a, b};
            best = k - first;
        }
        if (k == refs.size())
            return range;
        anchor = refs[k];
    }
}
inline vector<int> sample(const Index &x, Shot s, int limit) {
    set<int> ids;
    double t = x.time(s.begin), dt = (x.time(s.end) - t) / (limit - 1);
    int n = s.begin;
    for (int i = 0; i < limit; ++i) {
        double goal = t + dt * i;
        while (n < s.end && abs(x.time(n + 1) - goal) <= abs(x.time(n) - goal))
            ++n;
        ids.insert(n);
    }
    return {ids.begin(), ids.end()};
}
inline bool expression(const string &q) {
    return containsAny(q, {"目を", "両目", "まぶた", "瞼", "口を開", "口を閉", "視線", "微笑", "笑み",
                           "表情", "目が開", "目が閉", "eyes", "smile", "squint", "gaze"});
}
enum class Kind { Other, Narrow, Widen, Stop, Start };
inline Kind kind(const string &q) {
    if (containsAny(q, {"目を細め", "目をすがめ", "squint", "narrows his eyes", "narrows her eyes"}))
        return Kind::Narrow;
    if (containsAny(q, {"目を見開", "目を大きく開", "目を丸く", "目が大きく開", "eyes widen", "widens his eyes",
                        "widens her eyes"}))
        return Kind::Widen;
    if (containsAny(q, {"歩みを止め", "足を止め", "立ち止ま", "歩行を止め", "歩行を停止", "歩くのをやめ",
                        "歩くのを止め", "stops walking", "stop walking", "comes to a halt"}))
        return Kind::Stop;
    if (containsAny(q, {"歩き出", "歩きだ", "歩き始め", "歩きはじめ", "starts walking", "begins walking"}))
        return Kind::Start;
    return Kind::Other;
}
inline bool eligible(const J &c) {
    return c.at("negative") == false && c.at("camera") == false && c.at("specified_times").empty() &&
           !continuousClaim(c.at("quote")) && refine::orderedParts(c).is_null();
}
inline void guard(const Index &x, J &c, bool look) {
    if (!eligible(c))
        return;
    const string &q = c.at("quote").get_ref<const string &>();
    bool measure = kind(q) != Kind::Other || look;
    if (measure)
        c["temporal"] = true;
    if (c["verdict"] != "match")
        return;
    auto refs = c["frames"].get<vector<int>>();
    bool crossed = expression(q) && !refs.empty() && [&] {
        for (int i = refs.front() + 1; i <= refs.back(); ++i)
            if (split(x, i))
                return true;
        return false;
    }();
    if (measure || crossed) {
        c["verdict"] = "review";
        c["reason"] = crossed ? "別のカットをまたいで表情を比較できません" : "同じ人物の動作の前後を確認する必要があります";
    }
}
struct Pupil {
    double x = 0, y = 0;
    explicit operator bool() const { return x > 0 && x < 1 && y > 0 && y < 1; }
};
struct Eyes {
    pose::Face face{};
    double left = 0, right = 0;
    Pupil l{}, r{};
    explicit operator bool() const { return left > 0 && right > 0; }
};
using EyeDetector = function<Eyes(const Image &)>;
EyeDetector detector(bool cpuOnly);
struct EyeSample {
    int frame;
    Eyes eyes;
};
struct Change {
    int first, last;
    double before, after;
};
// Compare two sustained states of both eyes. A peak from a single
// noisy landmark, a wink or a complete blink is not a sustained squint.
inline optional<Change> aperture(const Index &x, const vector<EyeSample> &s, Kind request) {
    optional<Change> result;
    double best = .055;
    int start = 0;
    for (int j = 1; j < int(s.size()); ++j) {
        auto &u = s[j - 1].eyes.face, &v = s[j].eyes.face;
        double gap = x.time(s[j].frame) - x.time(s[j - 1].frame);
        bool reset = !s[j - 1].eyes || !s[j].eyes || gap <= 0 || gap > .29 ||
                     hypot((u.x - v.x) / u.width, (u.y - v.y) / u.height) > .45 ||
                     abs(v.width / u.width - 1) > .23 || abs(v.yaw - u.yaw) > 18;
        for (int n = s[j - 1].frame + 1; !reset && n <= s[j].frame; ++n)
            reset = split(x, n);
        if (reset) {
            start = j;
            continue;
        }
        if (gap < .075)
            continue;
        for (int i = start; i + 2 < j; ++i) {
            auto &a = s[i].eyes, &b = s[i + 1].eyes, &c = s[j - 1].eyes, &d = s[j].eyes;
            if (x.time(s[i + 1].frame) - x.time(s[i].frame) < .075 ||
                x.time(s[j].frame) - x.time(s[i].frame) > 2.5 ||
                abs(d.face.pitch - a.face.pitch) > 16 || abs(d.face.yaw - a.face.yaw) > 18)
                continue;
            auto delta = [&](double p, double q, double r, double t) {
                if (request == Kind::Narrow) {
                    swap(p, r);
                    swap(q, t);
                }
                double small = max(p, q), large = min(r, t);
                if (large < .21 || large < small * 1.22 || (request == Kind::Narrow && min(p, q) < .09))
                    return 0.;
                return large - small;
            };
            double score = min(delta(a.left, b.left, c.left, d.left), delta(a.right, b.right, c.right, d.right));
            if (score > best) {
                best = score;
                result = Change{s[i].frame, s[j].frame, (a.left + b.left + a.right + b.right) / 4,
                                (c.left + d.left + c.right + d.right) / 4};
            }
        }
    }
    return result;
}
struct Gaze {
    int direction;
    bool back, up;
    string target;
};
inline bool looking(const Eyes &e, int direction, bool up) {
    if (!e.l || !e.r || min(e.left, e.right) < .18 || e.face.yaw * direction < 15 ||
        abs(e.face.yaw) > 60 || abs(e.face.pitch) > 26)
        return false;
    double l = (e.l.x - .5) * direction, r = (e.r.x - .5) * direction;
    return min(l, r) > -.02 && (l + r) / 2 > .055 &&
           (!up || (min(e.l.y, e.r.y) > .57 && (e.l.y + e.r.y) / 2 > .62));
}
inline optional<Gaze> gaze(const J &c) {
    if (!c.at("target").is_string() || !eligible(c))
        return nullopt;
    string action = c.at("action"), target = c.at("target");
    if (target.starts_with("途中で"))
        target.erase(0, string("途中で").size());
    bool subject = target.ends_with("の視線");
    if (subject)
        target.resize(target.size() - string("の視線").size());
    if (target.empty())
        return nullopt;
    for (string side : {"右", "左", "右上", "左上"}) {
        bool back = action == "視線を" + side + "に戻す" || (subject && action == side + "に戻る");
        if (back || action == side + "に目をやる" || action == side + "へ目をやる" ||
            action == "視線を" + side + "に向ける" || action == "視線を" + side + "に移す")
            return Gaze{side.starts_with("右") ? 1 : -1, back, side.ends_with("上"), target};
    }
    return nullopt;
}
// Yaw selects candidate frames only. A look back requires evidence
// of all three states, including the original direction.
inline vector<int> gazeFrames(const Index &x, const vector<pose::Sample> &poses, Gaze g) {
    auto turn = pose::findTurn(x, poses, {g.direction, 0});
    if (!turn)
        return {};
    int a = turn->first, b = turn->last;
    vector<int> ids;
    if (g.back) {
        int i = a - 1;
        while (i >= 0 && poses[i].faces.size() == 1 && poses[i].faces[0].yaw * g.direction < 17)
            --i;
        if (i < 0 || poses[i].faces.size() != 1)
            return {};
        ids.push_back(poses[i].frame);
    }
    // Use the more pronounced of the two sustained estimates. The
    // trailing frame of a brief glance may already contain a blink.
    auto peak = [&](int i, int j, int sign) {
        return poses[i].faces[0].yaw * sign > poses[j].faces[0].yaw * sign ? i : j;
    };
    a = peak(a - 1, a, -g.direction);
    b = peak(b, b + 1, g.direction);
    ids.push_back(poses[a].frame);
    ids.push_back(poses[b].frame);
    for (size_t i = 0; i < poses.size(); ++i) {
        int n = poses[i].frame;
        if (n >= ids.front() && n <= ids.back() &&
            (poses[i].faces.size() != 1 || (n != ids.front() && !pose::linked(x, poses[i - 1], poses[i], 0))))
            return {};
    }
    for (int i = ids.front() + 1; i <= ids.back(); ++i)
        if (split(x, i))
            return {};
    return ids;
}
} // namespace transition
