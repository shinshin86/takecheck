#pragma once
#include "trajectory.hpp"
namespace trajectory {
struct Sequence {
    vector<int> ids;
    J signals;
    string local;
    string measured;
};
// Place the interior samples by cumulative visual change, with a time
// component so a pause or one-frame flash cannot consume the entire budget.
inline vector<int> choose(const Index &x, int first, span<const Change> changes) {
    int last = first + int(changes.size()) - 1;
    int count = min(5, last - first + 1);
    if (count == 1)
        return {first};
    vector<double> mass(changes.size());
    double duration = x.time(last) - x.time(first);
    for (int i = first + 1; i <= last; i++) {
        double dt = duration > 0 ? (x.time(i) - x.time(i - 1)) / duration : 1. / (last - first);
        double weight = min(.15, changes[i - first].score) + dt * .025 * (last - first);
        mass[i - first] = mass[i - first - 1] + weight;
    }
    vector<int> ids{first};
    for (int k = 1; k < count - 1; ++k) {
        double target = mass.back() * k / (count - 1);
        int best = ids.back() + 1;
        for (int i = best + 1; i <= last - (count - 1 - k); ++i)
            if (abs(mass[i - first] - target) < abs(mass[best - first] - target))
                best = i;
        ids.push_back(best);
    }
    ids.push_back(last);
    auto peak = max_element(changes.begin() + 1, changes.end(),
                            [](const auto &a, const auto &b) { return a.score < b.score; });
    int i = first + int(peak - changes.begin());
    if (count > 2 && peak->score > .24 && i < last) {
        auto nearest = min_element(ids.begin() + 1, ids.end() - 1,
                                   [i](int a, int b) { return abs(i - a) < abs(i - b); });
        *nearest = i;
    }
    return ids;
}

// Follow a region only while position and direction remain consistent.
// A track is local texture evidence, never a persistent person identifier.
struct Track {
    int start, last, steps;
    Flow origin, tip;
    double distance;
    bool accepts(int i, const Flow &f) const {
        if (i <= last || i > last + 3)
            return false;
        double length = hypot(f.dx, f.dy) * hypot(origin.dx, origin.dy);
        return origin.dx * f.dx + origin.dy * f.dy >= .84 * length &&
               hypot(f.x - origin.x, f.y - origin.y) <= .30;
    }
    double miss(const Flow &f) const {
        return hypot(f.x - tip.x - tip.dx, f.y - tip.y - tip.dy);
    }
};

inline vector<Track> follow(span<const Change> changes) {
    vector<Track> tracks;
    size_t begin = 0;
    for (int i = 1; i < int(changes.size()); ++i) {
        if (changes[i].score > .24)
            begin = tracks.size();
        for (auto &f : changes[i].regions) {
            if (f.support < 4 || f.magnitude() < .006)
                continue;
            double miss = .21;
            Track *nearest = nullptr;
            for (size_t k = begin; k < tracks.size(); k++) {
                auto &track = tracks[k];
                if (track.accepts(i, f) && track.miss(f) < miss) {
                    nearest = &track;
                    miss = track.miss(f);
                }
            }
            if (!nearest) {
                tracks.push_back({i - 1, i, 1, f, f, f.magnitude()});
            } else {
                nearest->last = i;
                nearest->tip = f;
                nearest->steps++;
                nearest->distance += f.magnitude();
            }
        }
    }
    stable_sort(tracks.begin(), tracks.end(), [](auto &a, auto &b) { return a.distance > b.distance; });
    return tracks;
}

struct Excursion {
    int first, last, peak;
};
// Detect brief departures that return to a similar view. The end is
// exclusive. Measured presentation time also handles variable frame rates.
inline vector<Excursion> excursions(const Index &x, int first, span<const View> views,
                                    span<const Change> changes) {
    vector<Excursion> result;
    for (int i = 1; i < int(views.size()); ++i) {
        if (changes[i].score <= .24)
            continue;
        int peak = i;
        for (int j = i + 1; j < int(views.size()) && x.time(first + j) - x.time(first + i) <= .25; ++j) {
            if (changes[j].score < .12)
                continue;
            if (difference(views[i - 1], views[j]) < min(.12, changes[i].score * .45)) {
                result.push_back({first + i, first + j, first + peak});
                i = j;
                break;
            }
            if (changes[j].score > changes[peak].score)
                peak = j;
        }
    }
    return result;
}

// Keep the surrounding scene for context. A brief excursion that returns to
// the previous image needs its own representative, even between time slots.
inline vector<int> evidence(const Index &x, int first, span<const Change> changes,
                            span<const Track> tracks, bool coherent) {
    int last = first + int(changes.size()) - 1;
    if (coherent || changes.size() <= 5)
        return choose(x, first, changes);
    vector<int> ids;
    for (auto [i, _] : select(x, first, last, 5, false))
        ids.push_back(i);
    if (ids.size() != 5)
        return choose(x, first, changes);
    auto peak = max_element(changes.begin() + 1, changes.end(),
                            [](auto &a, auto &b) { return a.score < b.score; });
    int anchor = first + int(peak - changes.begin());
    if (peak->score <= .24) {
        // At a reversal, the end of the outward movement is more useful
        // than another view of the object after it returns to its start.
        anchor = -1;
        for (const auto &a : tracks) {
            if (a.steps < 2 || a.distance < .045)
                continue;
            for (const auto &b : tracks) {
                if (b.steps < 2 || b.distance < .045 || b.start < a.last || b.start > a.last + 3 ||
                    a.miss(b.origin) > .18)
                    continue;
                auto &u = a.tip;
                auto &v = b.origin;
                if (u.dx * v.dx + u.dy * v.dy < -.75 * hypot(u.dx, u.dy) * hypot(v.dx, v.dy)) {
                    anchor = first + a.last;
                    break;
                }
            }
            if (anchor >= 0)
                break;
        }
    }
    if (anchor == last)
        --anchor;
    if (anchor > first && anchor < last) {
        auto nearest = min_element(ids.begin() + 1, ids.end() - 1,
                                   [anchor](int a, int b) { return abs(a - anchor) < abs(b - anchor); });
        *nearest = anchor;
    }
    return ids;
}

inline Sequence inspect(Job &job, int first, int last) {
    Timer timer;
    int n = last - first + 1;
    vector<View> views(n);
    set<int> all;
    auto &movie = job.movie();
    // Avoid a second seek for short clips, with a fixed cap for evidence.
    double w = movie.info.at("width"), h = movie.info.at("height");
    double scale = min(1., 448. / max(w, h));
    bool keep = job.opts.cmd == "describe" && memoryPressure() < 4 &&
                4 * ceil(w * scale) * ceil(h * scale) * n <= 24 * 1024 * 1024;
    for (int i = first; i <= last; i++) {
        all.insert(i);
        if (keep)
            job.thumbnails.try_emplace(i);
    }
    if (!keep && job.opts.cmd == "describe")
        for (auto [i, _] : select(job.idx, first, last, 5, false))
            job.thumbnails.try_emplace(i);
    movie.extract(job.idx, all, 448, [&](int i, Image &&img) {
        views[i - first].read(scaled(img, 192));
        if (job.thumbnails.contains(i))
            job.thumbnails.at(i) = std::move(img);
    }, OutputOrder::Independent);
    Sequence seq;
    seq.signals = {{"measured_frames", n}, {"coordinates", "display_normalized"}, {"brief_changes", J::array()},
                   {"vectors", J::array()}, {"abrupt_changes", J::array()}, {"tracks", J::array()}};
    auto simple = isolated(views, first);
    vector<Change> changes(n);
    for (int i = 1; i < n; ++i) {
        checkpoint();
        if (!simple.is_null())
            changes[i].score = difference(views[i - 1], views[i]);
        else
            changes[i] = compare(views[i - 1], views[i]);
        auto &m = changes[i];
        if (m.score > .24)
            seq.signals["abrupt_changes"].push_back(first + i);
        for (const auto &f : m.regions) {
            J v = {{"from", first + i - 1}, {"to", first + i}, {"x", f.x}, {"y", f.y},
                   {"dx", f.dx}, {"dy", f.dy}, {"support", f.support}};
            if (f.compensated)
                v["relative"] = {{"dx", f.relativeX}, {"dy", f.relativeY}};
            seq.signals["vectors"].push_back(std::move(v));
        }
    }
    if (!simple.is_null()) {
        seq.measured = simple["summary"];
        seq.signals["color_track"] = simple;
        auto add = [&](const J &region) {
            for (auto &p : region.at("path"))
                seq.ids.push_back(p.at("frame"));
        };
        if (simple.contains("regions")) {
            for (auto &region : simple.at("regions"))
                add(region);
            sort(seq.ids.begin(), seq.ids.end());
            seq.ids.erase(unique(seq.ids.begin(), seq.ids.end()), seq.ids.end());
        } else {
            add(simple);
        }
    } else {
        auto tracks = follow(changes);
        // Count each transition once. Duplicating a textured region should
        // not dilute the evidence for a persistent, independent motion.
        double total = 0;
        for (auto &c : changes) {
            double strongest = 0;
            for (auto &f : c.regions)
                if (f.support >= 4)
                    strongest = max(strongest, f.magnitude());
            total += strongest;
        }
        int consistent = count_if(tracks.begin(), tracks.end(), [](const Track &t) {
            return t.steps >= 2 && t.distance >= .045;
        });
        for (auto &t : tracks) {
            if (t.steps < 2 || t.distance < .045)
                continue;
            auto &f = t.origin;
            auto description = "画面" + f.zone() + "の一部が" + direction(f.dx, f.dy) + "へ移動";
            J track = {{"from", first + t.start}, {"to", first + t.last}, {"transitions", t.steps},
                       {"description", description}, {"x", f.x}, {"y", f.y},
                       {"end_x", t.tip.x + t.tip.dx}, {"end_y", t.tip.y + t.tip.dy}};
            if (consistent == 1 && t.distance >= .75 * total && seq.signals["abrupt_changes"].empty()) {
                seq.local = description;
                seq.signals["coherent_motion"] = track;
            }
            seq.signals["tracks"].push_back(std::move(track));
        }
        seq.ids = evidence(job.idx, first, changes, tracks, !seq.local.empty());
        // A transient needs both sides of the transition. Prefer these
        // neighbours over unrelated stills while retaining both endpoints.
        auto bursts = excursions(job.idx, first, views, changes);
        for (auto &clip : bursts) {
            seq.signals["brief_changes"].push_back({{"first", clip.first}, {"last", clip.last - 1},
                {"peak", clip.peak}, {"duration_s", job.idx.time(clip.last) - job.idx.time(clip.first)}});
        }
        if (bursts.size() == 1 && n > 5) {
            auto &burst = bursts.front();
            set<int> anchors{first, burst.first - 1, burst.peak, burst.last, last};
            for (int i : seq.ids)
                if (anchors.size() < 5)
                    anchors.insert(i);
            seq.ids.assign(anchors.begin(), anchors.end());
        }
    }
    erase_if(job.thumbnails, [&](auto &entry) {
        return !binary_search(seq.ids.begin(), seq.ids.end(), entry.first);
    });
    job.timings["trajectory_ms"] = timer.ms();
    return seq;
}
} // namespace trajectory
