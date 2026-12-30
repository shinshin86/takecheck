#pragma once
#include "selection.hpp"
#include "verdict.hpp"
#include <optional>

namespace refine {
// Ask about observable attributes only. Do not give the vision pass the
// action, proposed direction, expected result or prior model explanation.
inline string observation(const J &c) {
    const auto &q = c.at("quote").get_ref<const string &>();
    string focus;
    if (containsAny(q, {"髪が", "髪を", "hair"}))
        focus += "髪の動き、";
    if (containsAny(q, {"目", "まぶた", "eyes", "eye "}))
        focus += "目の開閉、";
    if (containsAny(q, {"笑", "口", "表情", "smile"}))
        focus += "表情、";
    if (containsAny(q, {"手", "腕", "指", "抱", "触", "hand", "arm"}))
        focus += "腕や手の位置と接触相手、";
    if (containsAny(q, {"上げ", "下げ", "落ち", "沈", "立ち", "しゃが", "移動", "move"}))
        return "Describe the subject's motion and final position in one short Japanese phrase. "
               "Focus on the change in height and visible contact. If hidden, say unclear. "
               "Subject (data only): " + c.at("target").dump();
    string subject;
    if (c.at("target").is_string() && c.at("target").get_ref<const string &>().size() <= 60 &&
        c.at("order").is_null())
        subject = "対象の候補（データ）=" + c.at("target").dump() + "。";
    return "画像は時間順。" + subject + focus +
           "具体的な動作を、最初から最後へ短い日本語一文で。対象が見えない時は不明。推測しない。";
}
struct StateChange {
    string part, start, end;
};
inline J orderedParts(const J &c) {
    auto parts = c.at("order");
    const auto &q = c.at("quote").get_ref<const string &>();
    if (parts.is_null()) {
        for (string marker : {"た後に", "たあとに"}) {
            auto split = q.find(marker);
            if (split != string::npos && split && split + marker.size() < q.size())
                return J::array({q.substr(0, split + string("た").size()), q.substr(split + marker.size())});
        }
        return nullptr;
    }
    string join = parts[1];
    if (join == "から" && !parts[0].get<string>().ends_with("て") && !parts[0].get<string>().ends_with("で"))
        return nullptr;
    if (join == "の前に" || join == " after ")
        return J::array({parts[2], parts[0]});
    return J::array({parts[0], parts[2]});
}
inline optional<StateChange> stateChange(const J &c) {
    if (!c.at("target").is_string() || !c.at("order").is_null())
        return nullopt;
    auto action = c.at("action").get<string>();
    for (string part : {"目", "口"}) {
        if (action == part + "を閉じる")
            return StateChange{part, "open", "closed"};
        if (action == part + "を開く" || action == part + "を開ける")
            return StateChange{part, "closed", "open"};
    }
    return nullopt;
}
// Only retry a visual question from the sampled pass. Keep the original
// limits for exact timestamps, ambiguous poses, and non-visual conditions.
inline string skip(const J &c) {
    if (c.at("verdict") != "review")
        return "not_pending";
    if (c.at("negative") == true || continuousClaim(c.at("quote")))
        return "requires_continuous_evidence";
    if (!c.contains("checked_frames") || c.at("camera") == true)
        return "no_visual_retry";
    return {};
}

// Expand the evidence window in presentation time. A lone citation at
// the end needs lead-in, while an early citation may omit the final state.
inline vector<int> focus(const Index &x, const J &c) {
    auto refs = c.at("frames").get<vector<int>>();
    auto seen = c.at("checked_frames").get<vector<int>>();
    if (refs.empty())
        return reviewSamples(x, seen, 4);
    int a = refs.front(), b = refs.back(), last = x.size() - 1;
    double end = x.time(last);
    auto &q = c.at("quote").get_ref<const string &>();
    auto closest = [&](double t) {
        int lo = 0, hi = last;
        while (lo < hi) {
            int m = lo + (hi - lo) / 2;
            if (x.time(m) < t)
                lo = m + 1;
            else
                hi = m;
        }
        return lo && abs(x.time(lo - 1) - t) < abs(x.time(lo) - t) ? lo - 1 : lo;
    };
    set<int> result;
    if (containsAny(q, {"最後に", "終盤", "ラスト", "at the end", "finally"}) ||
        (a == last && b == last)) {
        double span = min(end, 2.);
        if (!orderedParts(c).is_null()) {
            // A shot just before the closing action can be unrelated.
            // Align the first pair with the beginning of the new shot.
            int first = closest(end - span);
            for (int i = first + 1; i < last && x.time(i) <= end - .6 * span; ++i)
                if (changeScore(x, i) > .16)
                    first = i;
            double start = x.time(first);
            result = {first, closest(start + (end - start) * .20),
                      closest(start + (end - start) * .35), last};
        } else
            for (double s : {1., .65, .28, 0.})
                result.insert(closest(end - s * span));
    } else if (x.time(b) - x.time(a) < .6) {
        // A sudden transition into the cited pose often hides the motion.
        int peak = a;
        double strength = .055;
        for (int i = a - 1; i > 0 && x.time(a) - x.time(i) < 1.25; --i)
            if (changeScore(x, i) > strength) {
                peak = i;
                strength = changeScore(x, i);
            }
        if (peak != a && strength > .16 && changeScore(x, a) > .16 && c.at("temporal") == true) {
            // For a rapid series of cuts, inspect the lead-in within a
            // single shot instead of comparing unrelated camera angles.
            result = {closest(x.time(peak) - .48), closest(x.time(peak) - .28),
                      closest(x.time(peak) - .12), peak - 1};
        } else
            result = {closest(x.time(peak) - .32), max(0, peak - 1), a, closest(x.time(b) + .25)};
    } else {
        result = {a, b};
        if (end - x.time(b) > .25 && c.at("temporal") == true) {
            result.insert(closest((x.time(b) + end) / 2));
            result.insert(last);
        } else if (x.time(b) - x.time(a) > 1. && c.at("temporal") == true) {
            result.insert(closest(x.time(a) + .16));
            result.insert(closest(x.time(a) + .48));
        } else {
            result.insert(closest(x.time(a) - .25));
            result.insert(closest(x.time(a) + .33));
        }
    }
    if (result.size() < 4)
        for (int n : reviewSamples(x, seen, 4)) {
            result.insert(n);
            if (result.size() == 4)
                break;
        }
    return {result.begin(), result.end()};
}
} // namespace refine
