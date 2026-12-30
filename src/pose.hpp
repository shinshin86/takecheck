#pragma once
#include "selection.hpp"
#include <optional>

namespace pose {
// Screen coordinates. Positive yaw points right, positive pitch down.
struct Face {
    double x, y, width, height, yaw, pitch;
};
using Faces = vector<Face>;
Faces detect(const Image &image, bool cpuOnly = false);
struct Sample {
    int frame;
    Faces faces;
};
struct Turn {
    int direction;
    int tilt;
};

// Only simple head movements. Do not resolve other actions, eye contact,
// negation or a compound instruction from head angles alone.
inline optional<Turn> parse(string action) {
    int tilt = 0;
    for (string_view prefix : {"下を見てから", "下を向いてから", "上を見てから", "上を向いてから"}) {
        if (action.starts_with(prefix)) {
            tilt = prefix.starts_with("下") ? 1 : -1;
            action.erase(0, prefix.size());
            break;
        }
    }
    for (string side : {"左", "右"}) {
        int direction = side == "左" ? -1 : 1;
        for (string suffix : {"に振り向く", "へ振り向く", "を向く", "に顔を向ける", "へ顔を向ける"})
            if (action == side + suffix)
                return Turn{direction, tilt};
    }
    return nullopt;
}

inline set<int> sampleFrames(const Index &x) {
    set<int> ids;
    if (x.size() < 4 || x.end(x.size() - 1) > 10)
        return ids;
    for (int i = 0; i < x.size(); ++i)
        if (ids.empty() || x.time(i) - x.time(*ids.rbegin()) >= .32)
            ids.insert(i);
    return ids;
}

// Require an isolated face or two well separated faces. Reject changes in
// face count, crossings, gaps and cuts rather than inferring identity.
inline bool linked(const Index &x, const Sample &a, const Sample &b, size_t slot) {
    if (b.frame <= a.frame || a.faces.size() != b.faces.size() || a.faces.size() > 2 ||
        slot >= a.faces.size() || x.time(b.frame) - x.time(a.frame) > .5)
        return false;
    for (int i = a.frame + 1; i <= b.frame; ++i)
        if (x.time(i) > x.end(i - 1) + 1e-6 || changeScore(x, i) > cutThreshold)
            return false;
    auto &u = a.faces[slot], &v = b.faces[slot];
    double w = min(u.width, v.width), h = min(u.height, v.height);
    if (w <= 0 || h <= 0 || max(u.width, v.width) > w * 1.5 || max(u.height, v.height) > h * 1.5 ||
        hypot((u.x - v.x) / w, (u.y - v.y) / h) > .85)
        return false;
    if (a.faces.size() == 2) {
        double gap = min(a.faces[1].x - a.faces[0].x, b.faces[1].x - b.faces[0].x);
        if (gap < max(.10, max(u.width, v.width)) || abs(u.x - v.x) * 2 >= gap)
            return false;
    }
    return true;
}

struct Evidence {
    int first, last;
    size_t slot;
};
inline optional<Evidence> findTurn(const Index &x, const vector<Sample> &samples, Turn wanted) {
    optional<Evidence> best;
    double score = 0;
    for (int i = 1; i + 2 < int(samples.size()); ++i) {
        for (size_t slot = 0; slot < samples[i].faces.size(); ++slot) {
            if (!linked(x, samples[i - 1], samples[i], slot))
                continue;
            auto face = [&](int k) -> const Face & { return samples[k].faces[slot]; };
            if (wanted.tilt && min(face(i - 1).pitch * wanted.tilt, face(i).pitch * wanted.tilt) < 14)
                continue;
            double from = max(face(i - 1).yaw * wanted.direction, face(i).yaw * wanted.direction);
            if (from > 10)
                continue;
            for (int j = i + 1; j + 1 < int(samples.size()) && j <= i + 5; ++j) {
                if (!linked(x, samples[j - 1], samples[j], slot) || !linked(x, samples[j], samples[j + 1], slot))
                    break;
                double to = min(face(j).yaw * wanted.direction, face(j + 1).yaw * wanted.direction);
                if (to >= 22 && to - from >= 30 && to - from > score) {
                    best = Evidence{i, j, slot};
                    score = to - from;
                }
            }
        }
    }
    return best;
}
} // namespace pose
