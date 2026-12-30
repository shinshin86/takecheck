#pragma once
#include "take.hpp"

inline constexpr double cutThreshold = .24;
inline double changeScore(const Index &x, int i) {
    auto &m = x.motion.at(i);
    return m.at("luma_diff").get<double>() + .3 * m.at("color_diff").get<double>();
}

// Each video patch consumes two images. Never bind images across a
// discontinuity, including changes between (not just at) sampled frames.
// Among equally large matchings, prefer the shortest total time span.
inline vector<bool> temporalPairs(const Index &x, span<const int> ids) {
    struct Plan {
        int pairs = 0;
        double seconds = 0;
    };
    vector<Plan> best(ids.size() + 1);
    vector<bool> take(ids.size());
    for (int k = int(ids.size()) - 2; k >= 0; --k) {
        best[k] = best[k + 1];
        int a = ids[k], b = ids[k + 1];
        double dt = x.time(b) - x.time(a);
        if (dt <= 0 || dt > .5 || x.motion.size() != x.frames.size())
            continue;
        int n = a + 1;
        while (n <= b && changeScore(x, n) <= cutThreshold && x.time(n) <= x.end(n - 1) + 1e-6)
            ++n;
        if (n <= b)
            continue;
        Plan joined{1 + best[k + 2].pairs, dt + best[k + 2].seconds};
        if (joined.pairs > best[k].pairs ||
            (joined.pairs == best[k].pairs && joined.seconds <= best[k].seconds)) {
            best[k] = joined;
            take[k] = true;
        }
    }
    for (size_t k = 1; k < take.size(); ++k)
        if (take[k - 1])
            take[k] = false;
    return take;
}

// Measurements refer to screen brightness and apparent background motion.
// Neither is sufficient to identify a physical light source or camera rig.
inline void describeScene(J &event, const Index &x, int first, int last) {
    int reliable = 0, moving = 0, cuts = 0, gaps = 0;
    double low = 0, high = 0, level = 0;
    for (int i = first + 1; i <= last; ++i) {
        auto &m = x.motion.at(i);
        gaps += x.time(i) > x.end(i - 1) + 1e-6;
        level += m.at("exposure_delta").get<double>();
        low = min(low, level);
        high = max(high, level);
        if (changeScore(x, i) > cutThreshold) {
            ++cuts;
            continue;
        }
        if (!m.at("reason").is_null() || m.at("points") < 6)
            continue;
        ++reliable;
        if (abs(m.at("scale").get<double>() - 1.) > .015 ||
            abs(m.at("rotation_deg").get<double>()) > .5 ||
            hypot(m.at("dx").get<double>(), m.at("dy").get<double>()) > .65)
            ++moving;
    }
    int comparisons = last - first - cuts;
    event["scene_metrics"] = {{"brightness_range", high - low}, {"abrupt_changes", cuts},
                              {"gaps", gaps}, {"background_samples", reliable}, {"moving_samples", moving}};
    event["camera"] = reliable < 3 || reliable * 2 < comparisons ? "背景の動きは不明"
                      : moving >= 2 ? "背景に動きあり" : "背景の動きは小さい";
    event["lighting"] = last == first ? "明るさの変化は不明"
                        : high - low < .08 ? "画面の明るさはほぼ一定"
                        : level >= .08 ? "画面が明るくなる"
                        : level <= -.08 ? "画面が暗くなる" : "画面の明るさが途中で変化";
}

// Keep cuts and their context without spending all samples on one dissolve.
// Fill the remaining time gaps in proportion to their duration. Inside each
// slot, prefer a local movement peak close to the intended presentation time.
inline map<int, string> motionSamples(const Index &x, int a, int b, int limit) {
    map<int, string> result{{a, "first"}};
    if (a == b)
        return result;
    result[b] = "last";
    vector<pair<double, int>> cuts;
    for (int i = a + 1; i <= b; ++i) {
        double score = changeScore(x, i);
        if (score <= cutThreshold)
            continue;
        if (i > a + 1 && changeScore(x, i - 1) > cutThreshold) {
            if (score > cuts.back().first)
                cuts.back() = {score, i};
        } else {
            cuts.emplace_back(score, i);
        }
    }
    sort(cuts.begin(), cuts.end(), greater<>());
    double spacing = (x.time(b) - x.time(a)) / (limit - 1);
    int remainingCuts = limit / 2;
    vector<int> accepted;
    for (auto [_, i] : cuts) {
        if (!remainingCuts)
            break;
        if (any_of(accepted.begin(), accepted.end(),
                   [&](int j) { return abs(x.time(i) - x.time(j)) < min(.30, spacing * .5); }))
            continue;
        accepted.push_back(i);
        if (result.try_emplace(i, "cut_candidate").second)
            --remainingCuts;
    }
    for (int i : accepted) {
        if (!remainingCuts)
            break;
        if (result.try_emplace(i - 1, "before_cut_candidate").second)
            --remainingCuts;
    }
    struct Gap {
        int left, right, count = 0;
    };
    vector<Gap> gaps;
    for (auto it = result.begin(); next(it) != result.end(); ++it)
        gaps.push_back({it->first, next(it)->first});
    for (int n = result.size(); n < limit; ++n) {
        double best = -1;
        Gap *chosen = nullptr;
        for (auto &g : gaps) {
            if (g.right - g.left <= g.count + 1)
                continue;
            double width = (x.time(g.right) - x.time(g.left)) / (g.count + 1);
            if (width > best) {
                best = width;
                chosen = &g;
            }
        }
        if (!chosen)
            break;
        ++chosen->count;
    }
    for (auto [l, r, count] : gaps) {
        double step = (x.time(r) - x.time(l)) / (count + 1);
        int prev = l;
        for (int k = 1; k <= count; ++k) {
            double target = x.time(l) + k * step;
            int selected = prev + 1;
            double best = -INFINITY;
            for (int i = prev + 1; i <= r - (count - k) - 1; ++i) {
                double distance = abs(x.time(i) - target) / max(step, 1e-9);
                double change = changeScore(x, i);
                double weight = min(1., change / .05);
                // Bound the displacement even for flashes. With very uneven
                // PTS the nearest available frame can be outside this slot.
                double score = (distance < .32 ? weight : 0.) - distance;
                if (score > best) {
                    best = score;
                    selected = i;
                }
                if (x.time(i) > target && distance >= .32)
                    break;
            }
            result[selected] = changeScore(x, selected) > .018 ? "motion_peak" : "uniform";
            prev = selected;
        }
    }
    return result;
}

// Budget visual patches, not consecutive pairs of arbitrary samples.
// Allocate the first frame of each patch across the entire interval.
// Add motion context from the same shot, never across a detected cut.
inline map<int, string> videoSamples(const Index &x, int a, int b, int limit) {
    if (b - a + 1 <= limit || limit < 4)
        return motionSamples(x, a, b, limit);
    auto anchors = motionSamples(x, a, b, limit / 2);
    auto result = anchors;
    for (auto it = anchors.begin(); it != anchors.end(); ++it) {
        int center = it->first;
        int lo = it == anchors.begin() ? a : (prev(it)->first + center) / 2 + 1;
        int hi = next(it) == anchors.end() ? b : (next(it)->first + center) / 2;
        int best = -1;
        double quality = 0;
        for (int step : {-1, 1}) {
            for (int i = center + step; i >= lo && i <= hi; i += step) {
                double dt = abs(x.time(i) - x.time(center));
                int transition = max(i, i - step);
                double change = changeScore(x, transition);
                if (dt > .24 || change > cutThreshold || x.time(transition) > x.end(transition - 1) + 1e-6)
                    break;
                if (dt <= 0)
                    continue;
                double score = min(dt, .16) + min(.09, change);
                if (score > quality) {
                    quality = score;
                    best = i;
                }
            }
        }
        if (best >= 0)
            result.emplace(best, "motion_context");
    }
    return result;
}

// Keep both endpoints for context and fill the largest unsampled time
// intervals first. A model may cite only the beginning of a longer action.
inline vector<int> reviewSamples(const Index &x, const vector<int> &seen, int limit) {
    if (x.size() < 2 || limit < 2)
        return {};
    set<int> result{0, x.size() - 1};
    set<int> bounds = result;
    bounds.insert(seen.begin(), seen.end());
    while (int(result.size()) < limit) {
        double widest = 0;
        int left = 0, right = 0;
        for (auto it = bounds.begin(); next(it) != bounds.end(); ++it) {
            int a = *it, b = *next(it);
            double dt = x.time(b) - x.time(a);
            if (b > a + 1 && dt > widest) {
                left = a;
                right = b;
                widest = dt;
            }
        }
        if (!widest)
            break;
        int best = left + 1;
        double score = -INFINITY;
        for (int i = left + 1; i < right; ++i) {
            double offset = (x.time(i) - x.time(left)) / widest;
            double quality = min(.20, changeScore(x, i)) - abs(offset - .5);
            if (quality > score) {
                best = i;
                score = quality;
            }
        }
        result.insert(best);
        bounds.insert(best);
    }
    return {result.begin(), result.end()};
}

// Display every threshold crossing even when only one image from a rapid
// burst is passed to the model.
inline J changeCandidates(const Index &x, const set<int> &presented) {
    J changes = J::array();
    for (int i = 1; i < x.size(); ++i)
        if (changeScore(x, i) > cutThreshold)
            changes.push_back({{"frame", i}, {"time_s", x.time(i)}, {"observed", presented.contains(i)}});
    return changes;
}
