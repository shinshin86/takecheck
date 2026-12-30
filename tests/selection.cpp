#include "pose.hpp"

int main() {
    Index x;
    for (int i = 0; i <= 300; ++i) {
        x.frames.push_back({i, 30, 1, 30, i, 0});
        x.motion.push_back({{"luma_diff", 0.}, {"color_diff", 0.}});
    }
    for (int i = 40; i < 55; ++i)
        x.motion[i]["luma_diff"] = .31;
    x.motion[41]["luma_diff"] = .6;
    auto distributed = motionSamples(x, 0, 300, 8);
    if (distributed.size() != 8 || !distributed.contains(40) || !distributed.contains(41))
        return 1;
    int prev = 0;
    for (auto [i, _] : distributed) {
        if (i - prev > 60)
            return 2;
        prev = i;
    }
    if (prev != 300)
        return 3;
    x.motion[190]["luma_diff"] = .07;
    if (!motionSamples(x, 100, 300, 8).contains(190))
        return 4;
    for (int n = 1; n <= 80; ++n) {
        auto s = motionSamples(x, 20, 19 + n, 8);
        if (s.size() != size_t(min(n, 8)) || !s.contains(20) || !s.contains(19 + n))
            return 5;
    }
    for (int i : {210, 212, 214, 216})
        x.motion[i]["luma_diff"] = .55;
    auto burst = motionSamples(x, 100, 300, 16);
    set<int> ids;
    for (auto [i, _] : burst)
        ids.insert(i);
    auto changes = changeCandidates(x, ids);
    int marked = 0, observed = 0;
    for (auto &c : changes) {
        if (c["frame"] < 210)
            continue;
        ++marked;
        if (c["observed"] == true)
            ++observed;
    }
    if (marked != 4 || observed < 1 || observed == 4)
        return 6;
    if (temporalPairs(x, array{1, 11, 12}) != vector<bool>{false, true, false} ||
        temporalPairs(x, array{10, 11, 12, 13}) != vector<bool>{true, false, true, false})
        return 8;
    if (temporalPairs(x, array{38, 42, 70, 94}) != vector<bool>(4) ||
        temporalPairs(x, array{200, 211, 225, 226}) != vector<bool>{false, false, true, false})
        return 9;
    x.frames[12].duration = 0;
    if (temporalPairs(x, array{11, 14}) != vector<bool>{false, false})
        return 14;
    x.frames[12].duration = 1;
    for (int i = 1; i <= 300; ++i) {
        auto samples = videoSamples(x, 0, i, 8);
        if (samples.size() > 8 || samples.begin()->first != 0 || samples.rbegin()->first != i)
            return 11;
        vector<int> frames;
        for (auto [id, _] : samples)
            frames.push_back(id);
        auto pairs = temporalPairs(x, frames);
        for (size_t j = 0; j < pairs.size(); ++j) {
            if (!pairs[j])
                continue;
            if (j + 1 == pairs.size() || pairs[j + 1] || x.time(frames[j + 1]) - x.time(frames[j]) > .5)
                return 12;
            for (int k = frames[j] + 1; k <= frames[j + 1]; ++k)
                if (changeScore(x, k) > cutThreshold)
                    return 13;
        }
    }
    for (int i = 0; i < x.size(); ++i) {
        x.frames[i].pts = i / 3;
        x.motion[i]["luma_diff"] = 0.;
    }
    if (motionSamples(x, 0, 300, 8).size() != 8)
        return 7;
    if (temporalPairs(x, array{0, 1, 2}) != vector<bool>(3))
        return 10;
    auto extra = reviewSamples(x, {0, 1, 3, 4, 12, 18, 28, 300}, 5);
    if (extra.size() != 5 || extra.front() != 0 || extra.back() != 300 || extra[1] < 30 ||
        extra[2] < 150 || extra[3] < 210)
        return 15;
    return 0;
}
