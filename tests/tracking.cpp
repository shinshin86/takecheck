#include "tracking.hpp"
using namespace tracking;

int main() {
    vector<Subject> subjects(2);
    subjects[0].center = {.25, .3, .9};
    subjects[1].center = {.75, .3, .9};
    int serial = 0;
    link({}, subjects, serial, .12);
    vector<Subject> swapped{subjects[1], subjects[0]};
    swapped[0].center.x -= .025;
    link(subjects, swapped, serial, .12);
    if (swapped[0].id != 2 || swapped[1].id != 1)
        return 1;
    auto crowded = swapped;
    crowded[0].center = {.26, .3, 1};
    link(subjects, crowded, serial, .12);
    if (crowded[0].id <= 2 || crowded[1].id <= 2 || crowded[0].id == crowded[1].id)
        return 2;
    auto subject = [](double armY, double shift) {
        Subject s;
        s.id = 1;
        s.joints["left_shoulder"] = {.4, .4 + shift, .9};
        s.joints["left_wrist"] = {.4, armY + shift, .9};
        for (auto joint : {"wrist", "index_mcp", "middle_mcp"})
            s.joints[joint] = {.4, armY + shift, .9};
        return s;
    };
    auto a = subject(.7, 0), b = subject(.6, 0), c = subject(.5, 0);
    if (wristShift(a, b, c, "left") != -1 || wristShift(c, b, a, "left") != 1 ||
        wristShift(a, subject(.7, -.1), subject(.7, -.2), "left") || wristShift(a, b, c, "right"))
        return 3;
    if (handReversal(a, b, a) != -1 || handReversal(c, b, c) != 1 || handReversal(a, b, c))
        return 4;
    b.joints.erase("index_mcp");
    if (handReversal(a, b, a))
        return 5;
    b.id = 2;
    if (wristShift(a, b, c, "left"))
        return 6;
    Index x;
    for (int i = 0; i < 30; ++i) {
        x.frames.push_back({i, 30, 1, 30, i, 0});
        x.motion.push_back({{"luma_diff", 0.}, {"color_diff", 0.}});
    }
    if (!continuous(x, 0, 10) || continuous(x, 10, 26))
        return 7;
    x.motion[6]["luma_diff"] = .3;
    if (continuous(x, 0, 10))
        return 8;
    x.frames[16].duration = 0;
    if (continuous(x, 10, 20))
        return 9;
    Detection d;
    d.bodies = {a};
    d.hands = {a};
    d.hands[0].id = 5;
    auto links = wristLinks(d);
    if (links.size() != 1 || links.at(5) != pair<int, string>{1, "left"} ||
        !stableWrists({}, links).empty() || stableWrists(links, links).size() != 1)
        return 10;
    d.bodies[0].joints["right_wrist"] = {.41, .7, 1};
    if (!wristLinks(d).empty())
        return 11;
    d.bodies[0].joints.erase("left_wrist");
    if (!stableWrists(links, wristLinks(d)).empty())
        return 12;
    d.hands.push_back(a);
    if (!wristLinks(d).empty())
        return 13;
}
