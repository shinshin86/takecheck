#pragma once
#include "take.hpp"
#include "colour.hpp"
#include "motion.hpp"
#include <arm_neon.h>

// The coordinates here are normalized in display space, after the track
// transform. These vectors follow texture, not identities or body joints.
namespace trajectory {
constexpr int width = 128, height = 72, size = width * height;
struct Region {
    int n = 0, sx = 0, sy = 0, x0 = width, y0 = height, x1 = 0, y1 = 0;
    void add(int x, int y) {
        n++;
        sx += x;
        sy += y;
        x0 = min(x0, x);
        y0 = min(y0, y);
        x1 = max(x1, x);
        y1 = max(y1, y);
    }
    double x() const { return (double(sx) / n + .5) / width; }
    double y() const { return (double(sy) / n + .5) / height; }
    double density() const { return double(n) / ((x1 - x0 + 1) * (y1 - y0 + 1)); }
};
struct View {
    array<uint8_t, size> luma;
    array<Region, 6> colors;
    int background = 0;
    void read(const Image &img) {
        colors = {};
        array<int, 32> tones{};
        for (int y = 0; y < height; y++) {
            int row = (2 * y + 1) * img.h / (2 * height);
            for (int x = 0; x < width; x++) {
                int col = (2 * x + 1) * img.w / (2 * width);
                auto p = img.pixels.data() + (row * img.w + col) * 4;
                int r = p[0], g = p[1], b = p[2];
                int light = (r * 77 + g * 150 + b * 29) >> 8;
                luma[y * width + x] = light;
                int high = max({r, g, b}), d = high - min({r, g, b});
                if (d < 45) {
                    tones[light / 8]++;
                    continue;
                }
                if (high < 90 || d * 2 < high)
                    continue;
                double h = high == r ? double(g - b) / d : high == g ? 2. + double(b - r) / d
                                                                       : 4. + double(r - g) / d;
                int bin = lround(h);
                if (abs(h - bin) < .34)
                    colors[(bin + 6) % 6].add(x, y);
            }
        }
        background = 0;
        for (int i = 1; i < 31; i++)
            background = max(background, tones[i - 1] + tones[i] + tones[i + 1]);
    }
};
inline string direction(double dx, double dy) {
    string label;
    if (abs(dx) > abs(dy) * .55)
        label = dx > 0 ? "右" : "左";
    if (abs(dy) > abs(dx) * .55)
        label += dy > 0 ? "下" : "上";
    return label;
}

// Estimate one compact moving region on a stationary, possibly textured
// background. No object identity is implied. Reject fragmented masks,
// clipping, changes in apparent size and paths with repeated reversals.
inline J foreground(span<const View> views, span<const int> ids) {
    size_t n = views.size();
    if (n < 5 || n > 16 || n != ids.size())
        return nullptr;
    array<Region, 16> masks{};
    array<uint8_t, 16> column{};
    for (int p = 0; p < size; ++p) {
        for (size_t k = 0; k < n; ++k)
            column[k] = views[k].luma[p];
        nth_element(column.begin(), column.begin() + n / 2, column.begin() + n);
        int reference = column[n / 2];
        for (size_t k = 0; k < n; ++k)
            if (abs(views[k].luma[p] - reference) >= 32)
                masks[k].add(p % width, p / width);
    }
    int lo = size, hi = 0;
    for (size_t k = 0; k < n; ++k) {
        auto &m = masks[k];
        if (m.n < 32 || m.n > size / 4 || !m.x0 || !m.y0 || m.x1 == width - 1 ||
            m.y1 == height - 1 || m.density() < .55)
            return nullptr;
        lo = min(lo, m.n);
        hi = max(hi, m.n);
    }
    if (hi > 1.65 * lo)
        return nullptr;
    auto distance = [&](size_t i, size_t j) {
        return hypot(masks[i].x() - masks[j].x(), masks[i].y() - masks[j].y());
    };
    double length = 0, direct = distance(0, n - 1), chords = direct;
    size_t turn = 0;
    for (size_t k = 1; k < n; ++k) {
        length += distance(k - 1, k);
        double d = distance(0, k) + distance(k, n - 1);
        if (d > chords) {
            turn = k;
            chords = d;
        }
    }
    if (chords < direct + .06) {
        turn = 0;
        chords = direct;
    }
    if (length < .12 || length > chords * 1.15 + .03)
        return nullptr;
    J path = J::array();
    string description;
    size_t start = 0;
    for (size_t k = 0; k < n; ++k) {
        auto &m = masks[k];
        path.push_back({{"frame", ids[k]}, {"x", m.x()}, {"y", m.y()}});
        if (k && (k == turn || k + 1 == n)) {
            if (distance(start, k) < .08)
                return nullptr;
            if (!description.empty())
                description += "、次に";
            description += direction(m.x() - masks[start].x(), m.y() - masks[start].y()) + "へ移動";
            start = k;
        }
    }
    auto location = [](const Region &r) {
        string position = r.x() < .35 ? "左" : r.x() > .65 ? "右" : "";
        position += r.y() < .35 ? "上" : r.y() > .65 ? "下" : "";
        return "変化領域は画面" + (position.empty() ? "中央"s : position);
    };
    return {{"path", path}, {"description", description}, {"coordinates", "display_normalized"},
            {"start", location(masks[0])}, {"end", location(masks[n - 1])}};
}
// Estimate the centroid, size and possible reversal of one persistent
// colour region. Decline paths with gaps, clipping, jumps or several turns.
inline J colorPath(span<const View> frames, int first, int c) {
    auto at = [&](int i) -> const Region & { return frames[i].colors[c]; };
    if (at(0).n < 24 || frames.back().colors[c].n < 24)
        return nullptr;
    int end = int(frames.size()) - 1, turn = 0;
    double departure = 0., smallest = 1., largest = 0., length = 0.;
    bool valid = true;
    for (int i = 0; i <= end; ++i) {
        auto &r = at(i);
        if (r.n < 24 || r.n > size / 3 || r.density() < .66 || !r.x0 || !r.y0 ||
            r.x1 == width - 1 || r.y1 == height - 1) {
            valid = false;
            break;
        }
        double t = double(i) / end;
        double dev = hypot(r.x() - lerp(at(0).x(), at(end).x(), t),
                           r.y() - lerp(at(0).y(), at(end).y(), t));
        if (dev > departure) {
            departure = dev;
            turn = i;
        }
        smallest = min(smallest, double(r.n) / size);
        largest = max(largest, double(r.n) / size);
        if (i > 0) {
            auto &p = at(i - 1);
            double step = hypot(r.x() - p.x(), r.y() - p.y());
            length += step;
            if (step > .10 || max(r.n, p.n) > min(r.n, p.n) * 1.65)
                valid = false;
        }
    }
    if (!valid)
        return nullptr;
    vector<int> indices{0};
    if (departure >= .06)
        indices.push_back(turn);
    indices.push_back(end);
    string label = string(colour::names[c]) + "の領域";
    string movement;
    double chords = 0;
    J path = J::array();
    for (int i : indices) {
        auto &r = at(i);
        path.push_back({{"frame", first + i}, {"x", r.x()}, {"y", r.y()}, {"area", double(r.n) / size}});
    }
    for (size_t i = 1; i < indices.size(); ++i) {
        auto &a = at(indices[i - 1]), &b = at(indices[i]);
        double dx = b.x() - a.x(), dy = b.y() - a.y();
        double distance = hypot(dx, dy);
        chords += distance;
        if (distance >= .035) {
            if (!movement.empty())
                movement += "、次に";
            movement += direction(dx, dy) + "へ移動";
        }
    }
    if (length > chords * 1.28 + .09)
        return nullptr;
    double ratio = double(at(end).n) / at(0).n;
    if (ratio > 1.45 || ratio < .69) {
        if (largest / smallest > max(ratio, 1. / ratio) * 1.18)
            return nullptr;
        if (!movement.empty())
            movement += "し、";
        movement += ratio > 1 ? "拡大" : "縮小";
    } else if (largest > smallest * 1.35)
        return nullptr;
    if (movement.empty()) {
        if (departure > .018 || chords > .018 || largest > smallest * 1.18)
            return nullptr;
        movement = "ほぼ静止";
    }
    return {{"summary", label + "が" + movement + "。"}, {"path", path}, {"color", colour::names[c]}};
}

// Distinguish up to two compact, different-coloured regions on a neutral
// field. Never bridge an occlusion or assign an identity across a crossing.
inline J isolated(span<const View> frames, int first) {
    if (frames.size() < 3)
        return nullptr;
    vector<int> colors;
    for (int c = 0; c < 6; ++c)
        if (frames.front().colors[c].n >= 24)
            colors.push_back(c);
    if (colors.empty() || colors.size() > 2)
        return nullptr;
    for (auto &frame : frames) {
        int covered = frame.background;
        for (int c : colors)
            covered += frame.colors[c].n;
        if (covered < size * .98)
            return nullptr;
        for (int c = 0; c < 6; ++c)
            if (frame.colors[c].n >= 24 && find(colors.begin(), colors.end(), c) == colors.end())
                return nullptr;
        if (colors.size() == 2) {
            auto &a = frame.colors[colors[0]], &b = frame.colors[colors[1]];
            if (!(a.x1 < b.x0 || b.x1 < a.x0 || a.y1 < b.y0 || b.y1 < a.y0))
                return nullptr;
        }
    }
    auto firstPath = colorPath(frames, first, colors.front());
    if (firstPath.is_null() || colors.size() == 1)
        return firstPath;
    auto secondPath = colorPath(frames, first, colors.back());
    if (secondPath.is_null())
        return nullptr;
    return {{"summary", firstPath.at("summary").get<string>() + secondPath.at("summary").get<string>()},
            {"regions", {firstPath, secondPath}}};
}

// A single difference mask cannot distinguish opposing motions. Reuse
// compact colour tracks when both regions stay visible and separate.
inline J sampledMotion(span<const View> views, span<const int> ids) {
    if (ids.size() < 5 || views.size() != ids.size())
        return nullptr;
    auto two = isolated(views, 0);
    if (!two.contains("regions"))
        return foreground(views, ids);
    string start, end;
    auto locate = [](string &out, const J &r, const J &p) {
        if (!out.empty())
            out += "、";
        string z = p["x"] < .35 ? "左" : p["x"] > .65 ? "右" : "";
        z += p["y"] < .35 ? "上" : p["y"] > .65 ? "下" : "";
        out += r.at("color").get<string>() + "は画面" + (z.empty() ? "中央"s : z);
    };
    for (auto &r : two.at("regions")) {
        auto &path = r.at("path");
        for (auto &p : path)
            p["frame"] = ids[p.at("frame").get<size_t>()];
        locate(start, r, path.front());
        locate(end, r, path.back());
    }
    return {{"regions", two.at("regions")}, {"description", two.at("summary")},
            {"start", start}, {"end", end}, {"coordinates", "display_normalized"}};
}

inline int cost(const uint8_t *a, const uint8_t *b) {
    return motion::patchCost(a, b, width);
}
struct Match {
    int x, y, best = INT_MAX, second = INT_MAX;
};
inline Match match(const View &v, const uint8_t *patch, int x, int y) {
    Match m{x, y};
    for (int j = max(0, y - 9); j <= min(height - 8, y + 9); ++j)
        for (int i = max(0, x - 9); i <= min(width - 8, x + 9); ++i) {
            int e = cost(patch, v.luma.data() + j * width + i);
            if (e < m.best)
                m = {i, j, e, m.best};
            else
                m.second = min(m.second, e);
        }
    return m;
}
struct Flow {
    int support = 0;
    double x = 0, y = 0, dx = 0, dy = 0;
    double relativeX = 0, relativeY = 0;
    bool compensated = false;
    double magnitude() const {
        return hypot(compensated ? relativeX : dx, compensated ? relativeY : dy);
    }
    string zone() const {
        string z = x < .37 ? "左" : x > .63 ? "右" : "";
        z += y < .33 ? "上" : y > .67 ? "下" : "";
        return z.empty() ? "中央" : z;
    }
};
struct Change {
    double score = 0;
    vector<Flow> regions;
};
inline double difference(const View &a, const View &b) {
    int diff = 0;
    for (int i = 0; i < size; i += 16)
        diff += vaddlvq_u8(vabdq_u8(vld1q_u8(&a.luma[i]), vld1q_u8(&b.luma[i])));
    // A saturated cut may have almost no luma contrast. Include the
    // change in colour composition without treating translation as a cut.
    int shift = 0;
    for (size_t k = 0; k < a.colors.size(); ++k)
        shift += abs(a.colors[k].n - b.colors[k].n);
    return max(diff / (size * 255.), double(shift) / (4 * size));
}
inline Change compare(const View &a, const View &b) {
    Change result;
    result.score = difference(a, b);
    if (result.score > .24 || !result.score)
        return result;
    struct Vector { int x, y, u, v; };
    vector<Vector> vectors;
    for (int y = 0; y <= height - 8; y += 6)
        for (int x = 0; x <= width - 8; x += 6) {
            auto patch = &a.luma[y * width + x];
            int stay = cost(patch, &b.luma[y * width + x]);
            if (stay < 480)
                continue;
            auto m = match(b, patch, x, y);
            if (m.best > 1120 || 4 * m.best >= 3 * stay || m.second < m.best * 1.1 + 30)
                continue;
            auto reverse = match(a, b.luma.data() + m.y * width + m.x, m.x, m.y);
            if (abs(reverse.x - x) > 1 || abs(reverse.y - y) > 1)
                continue;
            vectors.push_back({x + 4, y + 4, m.x - x, m.y - y});
        }
    // Look for local consensus. A full-frame average would cancel the
    // opposite motions of two subjects, or mistake a cut for movement.
    vector<Flow> clusters;
    for (auto p : vectors) {
        int n = 0, sx = 0, sy = 0, u = 0, v = 0;
        for (auto q : vectors) {
            if (abs(q.x - p.x) > 30 || abs(q.y - p.y) > 24 ||
                abs(q.u - p.u) + abs(q.v - p.v) > 1 || q.u * p.u + q.v * p.v <= 0)
                continue;
            ++n;
            sx += q.x;
            sy += q.y;
            u += q.u;
            v += q.v;
        }
        if (n >= 3)
            clusters.push_back({n, double(sx) / (n * width), double(sy) / (n * height),
                                double(u) / (n * width), double(v) / (n * height)});
    }
    if (clusters.empty())
        return result;
    // Fit the perimeter on the SAME display-aligned planes as the local
    // search. Track rotation and translation about the centre of this grid.
    auto bg = motion::estimate(a.luma.data(), b.luma.data(), width, height);
    if (bg.at("reason").is_null()) {
        double theta = bg.at("rotation_deg").get<double>() * M_PI / 180;
        double scale = bg.at("scale");
        double alpha = scale * cos(theta) - 1, beta = scale * sin(theta);
        for (auto &f : clusters) {
            double x = (f.x - .5) * width, y = (f.y - .5) * height;
            f.relativeX = f.dx - (alpha * x - beta * y + bg.at("dx").get<double>()) / width;
            f.relativeY = f.dy - (beta * x + alpha * y + bg.at("dy").get<double>()) / height;
            f.compensated = true;
        }
    }
    // Retain spatially separate hypotheses. Rank by residual displacement
    // to stop a camera pan from displacing the foreground from the results.
    stable_sort(clusters.begin(), clusters.end(), [](const Flow &u, const Flow &v) {
        return u.support * u.magnitude() > v.support * v.magnitude();
    });
    for (auto &f : clusters) {
        bool overlaps = any_of(result.regions.begin(), result.regions.end(), [&](const Flow &g) {
            return abs(f.x - g.x) < .23 && abs(f.y - g.y) < .32;
        });
        if (!overlaps)
            result.regions.push_back(f);
        if (result.regions.size() == 4)
            break;
    }
    return result;
}
} // namespace trajectory
