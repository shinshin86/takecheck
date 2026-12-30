#include "pose.hpp"

int main() {
    auto left = pose::parse("下を向いてから左へ振り向く");
    auto right = pose::parse("上を見てから右に顔を向ける");
    if (!left || !right || left->direction != -1 || left->tilt != 1 || right->direction != 1 ||
        right->tilt != -1 || pose::parse("左を向く人に手を振る") || pose::parse("右に振り向くことはない"))
        return 1;
    Index x;
    for (int i = 0; i < 120; ++i) {
        x.frames.push_back({i, 30, 1, 30, i, 0});
        x.motion.push_back({{"luma_diff", 0.}, {"color_diff", 0.}});
    }
    if (pose::sampleFrames(x).size() != 12)
        return 2;
    vector<pose::Sample> seq;
    for (int i = 0; i < 5; ++i)
        seq.push_back({10 * i, {{.3, .5, .12, .2, -30, 10}, {.7, .5, .12, .2, 30. - 15 * i, 24}}});
    auto turn = pose::findTurn(x, seq, *left);
    if (turn)
        return 3; // Only one image facing left.
    seq.push_back({50, seq.back().faces});
    turn = pose::findTurn(x, seq, *left);
    if (!turn || turn->slot != 1 || turn->first != 1 || turn->last != 4 ||
        pose::findTurn(x, seq, {1, 1}) || pose::findTurn(x, seq, {-1, -1}))
        return 4;
    for (auto &s : seq) {
        s.faces[1].yaw *= -1;
        s.faces[1].pitch *= -1;
    }
    if (!pose::findTurn(x, seq, *right) || pose::findTurn(x, seq, *left))
        return 5;
    x.motion[26]["luma_diff"] = .9;
    if (pose::findTurn(x, seq, *right))
        return 6;
    x.motion[26]["luma_diff"] = 0.;
    seq[3].faces[1].x = .32;
    if (pose::findTurn(x, seq, *right))
        return 7;
    seq[3].faces.clear();
    if (pose::findTurn(x, seq, *right))
        return 8;
}
