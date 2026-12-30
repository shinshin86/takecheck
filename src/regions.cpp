#include "regions.hpp"
#include "motion.hpp"
#include "selection.hpp"

namespace regions {
namespace {
struct Match {
    int x = 0, y = 0, cost = INT_MAX, next = INT_MAX;
};
const uint8_t *patch(const Plane &p, int x, int y) {
    return p.data() + y * width + x;
}
Match match(const Plane &target, const uint8_t *src, int x, int y) {
    Match m;
    constexpr int radius = 6;
    for (int j = max(0, y - radius); j <= min(height - 8, y + radius); ++j)
        for (int i = max(0, x - radius); i <= min(width - 8, x + radius); ++i) {
            int cost = motion::patchCost(src, patch(target, i, j), width);
            if (cost < m.cost)
                m = {i, j, cost, m.cost};
            else
                m.next = min(m.next, cost);
        }
    return m;
}

// Faint or repetitive backgrounds can have ambiguous individual matches.
// Pool their costs on the perimeter, allowing translation only. Require
// independently textured patches in at least three quadrants to agree.
void translation(const Plane &a, const Plane &b, J &bg) {
    struct Sample { int x, y, quadrant; };
    constexpr int radius = 6, side = 2 * radius + 1;
    array<Sample, 16> samples{};
    int count = 0, coverage = 0;
    for (int y : {6, 17, 29, 40})
        for (int x : {6, 21, 36, 52, 67, 82}) {
            if ((y == 17 || y == 29) && (x != 6 && x != 82))
                continue;
            auto p = patch(a, x, y);
            if (motion::patchCost(p, p + 1, width) + motion::patchCost(p, p + width, width) < 300)
                continue;
            int quadrant = 1 << ((x >= width / 2) + 2 * (y >= height / 2));
            samples[count++] = {x, y, quadrant};
            coverage |= quadrant;
        }
    if (count < 6 || __builtin_popcount(coverage) < 3)
        return;
    array<int, side * side> costs{};
    auto cost = [&](int x, int y) -> int & { return costs[(y + radius) * side + x + radius]; };
    int mx = 0, my = 0, best = INT_MAX;
    for (int y = -radius; y <= radius; ++y)
        for (int x = -radius; x <= radius; ++x) {
            int &sum = cost(x, y);
            for (int i = 0; i < count; ++i) {
                auto s = samples[i];
                sum += min(720, motion::patchCost(patch(a, s.x, s.y), patch(b, s.x + x, s.y + y), width));
            }
            if (sum < best) {
                best = sum;
                mx = x;
                my = y;
            }
        }
    if (best > 400 * count)
        return;
    // On a periodic texture, a distant repeat can tie the local match.
    // Prefer the shortest equivalent displacement; require a clear gain
    // over zero motion before attributing any movement to the camera.
    for (int y = -radius; y <= radius; ++y)
        for (int x = -radius; x <= radius; ++x)
            if (cost(x, y) <= best * 1.04 + 4 * count && x * x + y * y < mx * mx + my * my) {
                mx = x;
                my = y;
            }
    best = cost(mx, my);
    if ((mx || my) && cost(0, 0) < 1.2 * best + 15 * count)
        return;
    int votes = 0;
    coverage = 0;
    for (int i = 0; i < count; ++i) {
        auto s = samples[i];
        if (motion::patchCost(patch(a, s.x, s.y), patch(b, s.x + mx, s.y + my), width) < 420) {
            ++votes;
            coverage |= s.quadrant;
        }
    }
    if (votes * 3 < 2 * count || __builtin_popcount(coverage) < 3)
        return;
    auto subpixel = [&](int i, int j) {
        if (abs(mx * i + my * j) == radius)
            return 0.;
        int l = cost(mx - i, my - j), r = cost(mx + i, my + j);
        return min(l, r) < best ? 0. : .5 * (l - r) / max(1, l + r - 2 * best);
    };
    bg.update({{"dx", mx + subpixel(1, 0)}, {"dy", my + subpixel(0, 1)},
               {"rotation_deg", 0.}, {"scale", 1.}, {"reason", nullptr}});
}

// Match patches near changes, including apparently stationary patches
// when the camera is following the subject. A single edge has no unique
// displacement along its length; discard it and require round-trip agreement.
vector<Observation> detect(const Plane &a, const Plane &b, const J &bg) {
    bool known = bg.at("reason").is_null();
    Vector offset;
    double alpha = 0, beta = 0;
    if (known) {
        double angle = bg.at("rotation_deg").get<double>() * M_PI / 180.;
        double scale = bg.at("scale");
        alpha = scale * cos(angle) - 1;
        beta = scale * sin(angle);
        offset = {bg.at("dx"), bg.at("dy")};
    }
    vector<Observation> points;
    for (int y = 0; y <= height - 8; y += 2)
        for (int x = 0; x <= width - 8; x += 2) {
            Vector p{double(x + 4), double(y + 4)}, u = p - Vector{width / 2, height / 2};
            auto camera = offset + Vector{alpha * u.x - beta * u.y, beta * u.x + alpha * u.y};
            int bx = x + lround(camera.x), by = y + lround(camera.y);
            if (bx < 0 || by < 0 || bx > width - 8 || by > height - 8)
                continue;
            auto src = patch(a, x, y);
            int still = motion::patchCost(src, patch(b, bx, by), width);
            if (still < 260)
                continue;
            auto m = match(b, src, x, y);
            if (m.cost > 990 || m.cost * 4 >= still * 3 || m.next <= 1.09 * m.cost + 25)
                continue;
            Vector delta{double(m.x - x), double(m.y - y)};
            auto relative = delta - camera;
            if (relative.length() < .68)
                continue;
            auto r = match(a, patch(b, m.x, m.y), m.x, m.y);
            if (abs(x - r.x) + abs(y - r.y) > 1)
                continue;
            points.push_back({p, delta, relative, 1, known});
        }

    // Pool local agreement in space and velocity. Opposite flows at a
    // crossing cannot cancel one another or contribute to the same vote.
    vector<Observation> candidates, selected;
    auto begin = points.begin();
    for (auto &p : points) {
        while (begin->center.y < p.center.y - 15)
            ++begin;
        Observation c{{}, {}, {}, 0, known};
        for (auto it = begin; it != points.end() && it->center.y <= p.center.y + 15; ++it) {
            auto &q = *it;
            auto d = q.center - p.center;
            auto dv = q.relative - p.relative;
            if (d.dot(d) > 15 * 15 || p.relative.dot(q.relative) <= 0 ||
                dv.dot(dv) > 1.15 * 1.15)
                continue;
            c.center = c.center + q.center;
            c.screen = c.screen + q.screen;
            c.relative = c.relative + q.relative;
            ++c.support;
        }
        if (c.support < 3)
            continue;
        double k = 1. / c.support;
        candidates.push_back({c.center * k, c.screen * k, c.relative * k, c.support, known});
    }
    stable_sort(candidates.begin(), candidates.end(), [](auto &l, auto &r) { return l.support > r.support; });
    for (auto &p : candidates) {
        if (none_of(selected.begin(), selected.end(), [&](auto &q) {
                return (p.center - q.center).length() < 19 && p.relative.dot(q.relative) > 0;
            }))
            selected.push_back(p);
        if (selected.size() == 6)
            break;
    }
    return selected;
}
} // namespace

void Tracker::close(const Segment &s) {
    if (s.steps < 3 || s.relative.length() < 4.5 || s.relative.length() < .80 * s.weight)
        return;
    best.push_back(s);
    if (best.size() > 24)
        best.erase(min_element(best.begin(), best.end(), [](auto &a, auto &b) { return a.rank() < b.rank(); }));
}

void Tracker::advance(const Index &x, int frame, span<const Observation> observations) {
    for (auto it = live.begin(); it != live.end();) {
        if (x.time(from) - x.time(it->last) > .14) {
            close(*it);
            it = live.erase(it);
        } else
            ++it;
    }
    for (auto &p : observations) {
        Segment *hit = nullptr;
        double closest = 11, second = INFINITY;
        for (auto &s : live) {
            if (s.last == frame || s.tip.compensated != p.compensated ||
                p.relative.dot(s.relative) < .64 * p.relative.length() * s.relative.length())
                continue;
            double miss = (s.tip.center + s.tip.screen - p.center).length();
            if (miss < closest) {
                second = hit ? closest : INFINITY;
                closest = miss;
                hit = &s;
            } else
                second = min(second, miss);
        }
        if (second < 1.4 * closest + 1.)
            continue;
        if (!hit) {
            live.push_back({from, frame, frame, 0, 0, p, p.center});
            hit = &live.back();
            hit->record(from, p.center);
        }
        auto &s = *hit;
        s.last = frame;
        ++s.steps;
        s.votes += p.support;
        s.tip = p;
        s.screen = s.screen + p.screen;
        s.relative = s.relative + p.relative;
        s.weight += p.relative.length();
        s.record(frame, p.center + p.screen);
        double speed = p.relative.length() / (x.time(frame) - x.time(from));
        if (speed > s.top) {
            s.peak = frame;
            s.top = speed;
        }
    }
}

void Tracker::push(const Index &x, int n, const Plane &pixels) {
    // A lighting step looks like a cut. Bridge it only when subtracting
    // the mean shift restores the same scene at almost all pixels.
    bool cut = changeScore(x, n) > .16;
    exposure += x.motion[n].value("exposure_delta", 0.) * 255;
    Plane balanced;
    bool compensate = abs(exposure) > 8;
    if (from >= 0 && compensate && (cut || x.time(n) - x.time(from) >= .05 || n + 1 == x.size())) {
        int shift = lround(exposure), outliers = 0, error = 0;
        for (size_t i = 0; i < pixels.size(); ++i) {
            balanced[i] = clamp(pixels[i] - shift, 0, 255);
            int cost = abs(anchor[i] - balanced[i]);
            error += cost;
            outliers += cost > 18;
        }
        if (error < 3 * width * height && outliers < width * height / 40)
            cut = false;
    }
    if (from < 0 || cut || x.time(n) <= x.time(n - 1) ||
        x.time(n) > x.end(n - 1) + 1e-6 || x.time(n) - x.time(from) > .18) {
        for (auto &s : live)
            close(s);
        live.clear();
    } else {
        if (x.time(n) - x.time(from) < .05 && n + 1 < x.size())
            return;
        // Accumulate sub-pixel motion when a short baseline was inconclusive.
        // The window is time bounded even on static and variable-rate clips.
        auto &target = compensate ? balanced : pixels;
        if (anchor != target) {
            auto bg = n == from + 1 && !compensate ? x.motion[n] :
                      motion::estimate(anchor.data(), target.data(), width, height);
            if (!bg.at("reason").is_null())
                translation(anchor, target, bg);
            auto observations = detect(anchor, target, bg);
            if (observations.empty() && x.time(n) - x.time(from) < .125 &&
                (!bg.at("reason").is_null() || hypot(bg.at("dx").get<double>(), bg.at("dy").get<double>()) < 1.5))
                return;
            advance(x, n, observations);
        }
    }
    from = n;
    exposure = 0;
    anchor = pixels;
}

J Tracker::finish(const Index &x, Display display) {
    for (auto &s : live)
        close(s);
    live.clear();
    stable_sort(best.begin(), best.end(), [](auto &a, auto &b) { return a.first < b.first; });
    J out = J::array();
    auto xy = [](Vector p) { return J::array({round(p.x * 10000) / 10000, round(p.y * 10000) / 10000}); };
    for (auto &s : best) {
        // Integer patch offsets accumulate quantization bias on slow motion.
        // Re-anchor to the observed region if its long baseline agrees with
        // the local flow. Changing support on a deforming object can move
        // the centroid independently, so reject large or transverse jumps.
        auto observed = s.tip.center + s.tip.screen - s.start;
        auto correction = observed - s.screen;
        auto adjusted = s.relative + correction;
        if (correction.length() <= 3 + .4 * s.weight && adjusted.length() >= .4 * s.weight &&
            adjusted.dot(s.relative) > .94 * adjusted.length() * s.relative.length()) {
            s.relative = adjusted;
            s.screen = observed;
        }
        auto relative = display.map(s.relative);
        string dir = abs(relative.x) >= abs(relative.y) ? (relative.x > 0 ? "right" : "left")
                                                       : (relative.y > 0 ? "down" : "up");
        auto start = display.map(s.start) + display.origin;
        auto end = display.map(s.tip.center + s.tip.screen) + display.origin;
        J item = {{"frames", {s.first, s.peak, s.last}}, {"interval_s", {x.time(s.first), x.end(s.last)}},
                  {"start", xy(start)}, {"end", xy(end)}, {"direction", dir}, {"steps", s.steps},
                  {"support", s.votes}, {"screen_delta", xy(display.map(s.screen))},
                  {"relative_delta", s.tip.compensated ? xy(relative) : J(nullptr)}};
        J path = J::array();
        for (int i = 0; i < s.count; ++i)
            path.push_back({s.path[i].first, xy(display.map(s.path[i].second) + display.origin)});
        if (s.path[s.count - 1].first != s.last)
            path.push_back({s.last, xy(end)});
        item["path"] = std::move(path);
        out.push_back(std::move(item));
    }
    return out;
}
// Use the endpoints of isolated movements, particularly a turning point
// between two segments. Leave crowded scenes to the usual shot sampler.
void selectFrames(const Index &x, set<int> &frames) {
    if (x.regions.size() > 3)
        return;
    for (auto &r : x.regions) {
        if (r.at("steps") < 4)
            continue;
        for (int i : {0, 2})
            if (frames.size() < 8)
                frames.insert(r.at("frames")[i].get<int>());
    }
}

// A region has no identity. It can narrow a visual retry or veto an
// unsupported direction, never establish a subject or grant a match.
void guard(const Index &x, J &c) {
    if (!c.contains("checked_frames") || c.at("negative") == true || c.at("camera") == true ||
        !c.at("target").is_string() || !c.at("order").is_null() || !c.at("specified_times").empty() ||
        x.regions.size() > 2)
        return;
    string action = c.at("action");
    if (action.starts_with("画面"))
        action.erase(0, string("画面").size());
    string wanted;
    for (auto [label, direction] : {pair{"右", "right"}, {"左", "left"}, {"上", "up"}, {"下", "down"}}) {
        if (!action.starts_with(label))
            continue;
        string tail = action.substr(string(label).size());
        if (tail == "へ移動する" || tail == "に移動する" || tail == "へ動く" || tail == "に動く" ||
            tail == "へ進む" || tail == "に進む")
            wanted = direction;
    }
    if (wanted.empty() || x.motion.size() != x.frames.size())
        return;
    // An opposite movement elsewhere in the clip says nothing about the
    // target in another shot. Keep the normal visual retry in that case.
    for (int i = 1; i < x.size(); ++i)
        if (changeScore(x, i) > .16 || x.time(i) <= x.time(i - 1) || x.time(i) > x.end(i - 1) + 1e-6)
            return;
    auto abstain = [&](string why, string reason) {
        c["verdict"] = "review";
        c["reason"] = reason;
        c["refinement_skip"] = why;
    };
    if (x.regions.empty()) {
        double total = 0;
        for (int i = 1; i < x.size() && total < .0005; ++i)
            total += changeScore(x, i);
        if (x.size() > 1 && total < .0005)
            abstain("static_preview", "縮小画像に移動を確認できません");
        return;
    }
    const J *candidate = nullptr;
    bool horizontal = wanted == "right" || wanted == "left";
    for (auto &r : x.regions) {
        auto &s = r.at("screen_delta");
        auto &d = r.at("relative_delta");
        double along = s[horizontal ? 0 : 1], across = s[horizontal ? 1 : 0];
        if (r.at("steps") < 4 || abs(along) < .08 || abs(across) > .4 * abs(along) ||
            (!d.is_null() && hypot(s[0].get<double>() - d[0].get<double>(),
                                   s[1].get<double>() - d[1].get<double>()) > .04))
            return;
        if (r.at("direction") == wanted) {
            if (candidate)
                return;
            candidate = &r;
        }
    }
    if (!candidate) {
        if (x.regions.size() == 1)
            abstain("direction_conflict", "追跡できた領域は逆向きで、指定の移動は確認できません");
        return;
    }
    auto &f = candidate->at("frames");
    int a = f.front(), b = f.back();
    auto &refs = c.at("frames");
    c["motion_window"] = {a, b};
    if (x.regions.size() == 2 && c["verdict"] == "match" &&
        (refs.size() < 2 || refs.front() >= b || refs.back() <= a ||
         (refs.front() < a && refs.back() > b))) {
        c["verdict"] = "review";
        c["reason"] = "引用したコマだけでは移動の向きを確認できません";
    }
}
} // namespace regions
