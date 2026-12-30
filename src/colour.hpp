#pragma once
#include "take.hpp"
namespace colour {
// Video-range NV12. Accept only strongly saturated regions close to a
// primary/secondary hue. No colour inference for texture or low chroma.
inline constexpr array<string_view, 6> names = {"赤", "黄", "緑", "シアン", "青", "マゼンタ"};
inline int classify(int y, int cb, int cr) {
    double luma = 1.164 * (y - 16);
    double r = clamp(luma + 1.596 * (cr - 128), 0., 255.);
    double g = clamp(luma - .392 * (cb - 128) - .813 * (cr - 128), 0., 255.);
    double b = clamp(luma + 2.017 * (cb - 128), 0., 255.);
    auto high = max({r, g, b});
    auto d = high - min({r, g, b});
    if (high < 85 || d < .6 * high)
        return -1;
    double hue = high == r ? (g - b) / d : high == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    int bin = round(hue);
    if (abs(hue - bin) > .28)
        return -1;
    return (bin + 6) % 6;
}
inline bool check(J &c, const Index &x, const vector<int> &observed) {
    if (c["negative"] == true || c["order"].is_null() || x.motion.empty())
        return false;
    auto parts = c["order"].get<vector<string>>();
    auto a = parts[0], b = parts[2];
    for (string prefix : {"背景は", "背景が", "画面は", "画面が"})
        if (a.starts_with(prefix))
            a.erase(0, prefix.size());
    for (string suffix : {"に変わる", "に変化する", "が映る", "になる", "に切り替わる", "に変化", "が出る"})
        if (b.ends_with(suffix))
            b.resize(b.size() - suffix.size());
    if (a.ends_with("色"))
        a.resize(a.size() - 3);
    if (b.ends_with("色"))
        b.resize(b.size() - 3);
    auto known = [](string s) { return find(names.begin(), names.end(), s) != names.end(); };
    if (a == b || !known(a) || !known(b))
        return false;
    if (parts[1] == "の前に")
        swap(a, b);
    // Mixed scenes do not establish the order of two colour fields.
    auto inconclusive = [&]() {
        c["verdict"] = "review";
        c["reason"] = "全区間で色の切り替わりを一つに特定できません";
        return true;
    };
    vector<pair<int, string>> runs;
    for (int i = 0; i < x.size(); i++) {
        if (i > 0 && x.time(i) - x.end(i - 1) > 1e-6)
            return inconclusive();
        auto h = x.motion[i].value("field_colour", "");
        if (h.empty())
            return inconclusive();
        if (runs.empty() || runs.back().second != h)
            runs.emplace_back(i, h);
    }
    if (runs.size() != 2)
        return inconclusive();
    auto first = runs[0].second, second = runs[1].second;
    bool same = a == first && b == second;
    if (!same && !(b == first && a == second))
        return inconclusive();
    auto it = lower_bound(observed.begin(), observed.end(), runs[1].first);
    if (it == observed.end() || it == observed.begin())
        return inconclusive();
    c["verdict"] = same ? "match" : "mismatch";
    c["reason"] =
        "全コマの色を測定し、画面の大部分が" + first + "から" + second + "へ変わることを確認しました";
    c["frames"] = J::array({runs[1].first - 1, runs[1].first});
    c["evidence_source"] = "measured_colour";
    c["transition_frame"] = runs[1].first;
    return true;
}
} // namespace colour
