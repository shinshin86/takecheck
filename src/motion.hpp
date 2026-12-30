#pragma once
#include "take.hpp"
#include <arm_neon.h>
namespace motion {
inline int patchCost(const uint8_t *a, const uint8_t *b, int stride) {
    auto s = vabdl_u8(vld1_u8(a), vld1_u8(b));
    for (int k = 1; k < 8; ++k)
        s = vabal_u8(s, vld1_u8(a + k * stride), vld1_u8(b + k * stride));
    return vaddvq_u16(s);
}
struct Point {
    double x, y, u, v;
};
struct Fit {
    double a, b, dx, dy;
    double error(Point p) const { return hypot(p.u - a * p.x + b * p.y - dx, p.v - b * p.x - a * p.y - dy); }
};
inline Fit fit(span<const Point> matches) {
    double x = 0, y = 0, u = 0, v = 0;
    for (auto p : matches) {
        x += p.x;
        y += p.y;
        u += p.u;
        v += p.v;
    }
    double n = matches.size();
    x /= n;
    y /= n;
    u /= n;
    v /= n;
    double a = 0, b = 0, r = 0;
    for (auto p : matches) {
        a += (p.x - x) * (p.u - u) + (p.y - y) * (p.v - v);
        b += (p.x - x) * (p.v - v) - (p.y - y) * (p.u - u);
        r += pow(p.x - x, 2) + pow(p.y - y, 2);
    }
    a /= r;
    b /= r;
    return {a, b, u - a * x + b * y, v - b * x - a * y};
}
// Compare textured patches near the image perimeter. Reject ambiguous or
// sparsely distributed matches before reporting a similarity transform.
inline J estimate(const uint8_t *prev, const uint8_t *cur, int w, int h) {
    J out = {{"points", 0},      {"dx", nullptr},           {"dy", nullptr},
             {"scale", nullptr}, {"rotation_deg", nullptr}, {"reason", "insufficient_background"}};
    vector<Point> matches;
    for (int y = 7; y < h - 7; y += 6)
        for (int x = 7; x < w - 7; x += 7) {
            if (abs(x - w / 2) < w / 4 && abs(y - h / 2) < h / 4)
                continue;
            auto src = prev + y * w + x;
            int lo = 255, hi = 0;
            for (int j = -2; j <= 2; j++)
                for (int i = -2; i <= 2; i++) {
                    int v = src[j * w + i];
                    lo = min(lo, v);
                    hi = max(hi, v);
                }
            if (hi - lo < 30)
                continue;
            int best = INT_MAX, next = INT_MAX, mx = 0, my = 0;
            // Evaluate eight horizontal offsets together. Compare lane costs
            // in scalar search order to retain the same tie and ratio tests.
            for (int dy = -4; dy <= 4; dy++) {
                auto target = cur + (y + dy) * w + x;
                uint16x8_t sum = vdupq_n_u16(0);
                int last = 0;
                for (int j = -2; j <= 2; j++) {
                    for (int i = -2; i <= 2; i++) {
                        int k = j * w + i;
                        sum = vabal_u8(sum, vdup_n_u8(src[k]), vld1_u8(target + k - 4));
                        last += abs(src[k] - target[k + 4]);
                    }
                }
                uint16_t costs[9];
                vst1q_u16(costs, sum);
                costs[8] = last;
                for (int lane = 0; lane < 9; ++lane) {
                    int cost = costs[lane];
                    if (cost < best) {
                        next = best;
                        best = cost;
                        mx = lane - 4;
                        my = dy;
                    } else
                        next = min(next, cost);
                }
            }
            if (best < 400 && best + .12 * next < next)
                matches.push_back(
                    {double(x - w / 2), double(y - h / 2), double(x + mx - w / 2), double(y + my - h / 2)});
        }
    if (matches.size() < 6)
        return out;
    vector<Point> base, inliers;
    base.reserve(matches.size());
    inliers.reserve(matches.size());
    for (size_t i = 0; i < matches.size() && base.size() < matches.size(); i++)
        for (size_t j = i + 1; j < matches.size(); j++) {
            auto a = matches[i], b = matches[j];
            if (hypot(a.x - b.x, a.y - b.y) < w * .3)
                continue;
            auto transform = fit(array{a, b});
            inliers.clear();
            for (size_t k = 0; k < matches.size(); ++k) {
                // A tie retains the first fit. Stop once this pair cannot win.
                if (inliers.size() + matches.size() - k <= base.size())
                    break;
                auto p = matches[k];
                if (transform.error(p) < 1.1)
                    inliers.push_back(p);
            }
            if (inliers.size() > base.size())
                base.swap(inliers);
            if (base.size() == matches.size())
                break;
        }
    int quadrants = 0;
    for (auto p : base)
        quadrants |= 1 << ((p.x >= 0) + 2 * (p.y >= 0));
    out["points"] = base.size();
    if (base.size() < 6 || base.size() < matches.size() * .65 || __builtin_popcount(quadrants) < 3)
        return out;
    auto t = fit(base);
    out.update({{"dx", t.dx},
                {"dy", t.dy},
                {"scale", hypot(t.a, t.b)},
                {"rotation_deg", atan2(t.b, t.a) * 180 / M_PI},
                {"reason", nullptr}});
    return out;
}
} // namespace motion
