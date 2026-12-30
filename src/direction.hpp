#pragma once
#include "verdict.hpp"
// An independent consistency check. Only isolated, similarly sized chromatic
// regions are usable. A centroid never establishes object identity.
inline void checkDirection(Job &job, J &check) {
    auto text = check["quote"].get<string>();
    int direction = containsAny(text, {"右に", "右へ", "right"})  ? 1
                    : containsAny(text, {"左に", "左へ", "left"}) ? -1
                                                                  : 0;
    if (!direction || check["frames"].size() < 2 || check["camera"] == true)
        return;
    int hue = containsAny(text, {"黄", "yellow"})  ? 60
              : containsAny(text, {"青", "blue"})  ? 240
              : containsAny(text, {"緑", "green"}) ? 120
              : containsAny(text, {"赤", "red"})   ? 0
                                                   : -1;
    if (hue < 0)
        return;
    set<int> ids = check["frames"].get<set<int>>();
    map<int, double> coords;
    double smallest = 1, largest = 0;
    job.movie().extract(job.idx, ids, 448, [&](int n, const Image &frame) {
        double sum = 0, count = 0;
        int left = frame.w, right = 0;
        for (int y = 0; y < frame.h; y++)
            for (int x = 0; x < frame.w; x++) {
                auto p = frame.pixels.data() + 4 * (y * frame.w + x);
                double r = p[0], g = p[1], b = p[2], v = max({r, g, b}), d = v - min({r, g, b});
                if (v < 80 || d < v * .5)
                    continue;
                double h = 60 * (v == r ? (g - b) / d : v == g ? 2 + (b - r) / d : 4 + (r - g) / d);
                if (abs(remainder(h - hue, 360.)) > 23)
                    continue;
                sum += x;
                left = min(left, x);
                right = max(right, x);
                count++;
            }
        double fraction = count / (frame.w * frame.h);
        if (fraction < .002 || fraction > .3 || right - left > .55 * frame.w)
            return;
        smallest = min(fraction, smallest);
        largest = max(fraction, largest);
        coords[n] = sum / (count * frame.w);
    });
    if (coords.size() < 2 || largest > smallest * 2.5)
        return;
    auto [a, start] = *coords.begin();
    auto [b, end] = *coords.rbegin();
    check["position_check"] = {{"first", a}, {"last", b}, {"x_start", start}, {"x_end", end}};
    bool match = check["verdict"] == "match", mismatch = check["verdict"] == "mismatch";
    double displacement = (end - start) * direction;
    if ((match && displacement < .025) || (mismatch && displacement > .025)) {
        check["verdict"] = "review";
        check["reason"] = "色領域の位置変化と方向の判定が一致しません。原寸で対象を確認してください。";
    }
}
