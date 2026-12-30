#include "refine.hpp"
#include "vertical.hpp"

int main() {
    Index x;
    for (int i = 0; i < 100; ++i) {
        x.frames.push_back({i, 25, 1, 25, i, 0});
        x.motion.push_back({{"luma_diff", 0.}, {"color_diff", 0.}});
    }
    J c = {{"quote", "子どもが右手を上げる"}, {"target", "子ども"}, {"order", nullptr},
           {"verdict", "review"}, {"frames", {46, 48}}, {"checked_frames", {0, 46, 48, 99}},
           {"temporal", true}, {"camera", false}, {"negative", false}};
    auto q = refine::observation(c);
    if (!refine::skip(c).empty() || q.find("上げ") != string::npos || q.find("子ども") == string::npos)
        return 1;
    for (auto v : {"match", "mismatch", "unknown"}) {
        c["verdict"] = v;
        if (refine::skip(c).empty())
            return 2;
    }
    c["verdict"] = "review";
    x.motion[35]["luma_diff"] = .24;
    auto ids = refine::focus(x, c);
    if (ids.size() != 4 || !is_sorted(ids.begin(), ids.end()) || ids.front() >= 35 || ids.back() <= 48)
        return 3;
    c["frames"] = {99};
    ids = refine::focus(x, c);
    if (ids.size() != 4 || ids.front() < 49 || ids.back() != 99)
        return 4;
    c["frames"] = {0, 30};
    ids = refine::focus(x, c);
    if (ids.size() != 4 || ids.back() != 99)
        return 5;
    c["frames"] = J::array();
    ids = refine::focus(x, c);
    if (ids.front() != 0 || ids.back() != 99)
        return 6;
    c["negative"] = true;
    if (refine::skip(c).empty())
        return 7;
    c["negative"] = false;
    c["quote"] = "全編で明るい";
    if (refine::skip(c).empty())
        return 8;
    c["quote"] = "12.5秒に箱が映る";
    c.erase("checked_frames");
    if (refine::skip(c).empty())
        return 9;
    c["quote"] = "椅子を引いた後にコートを脱ぐ";
    if (refine::orderedParts(c) != J::array({"椅子を引いた", "コートを脱ぐ"}))
        return 10;
    c["quote"] = "箱の中から風船が出る";
    c["order"] = eventOrder(c["quote"]);
    if (!refine::orderedParts(c).is_null())
        return 11;
    c["quote"] = "jump after running";
    c["order"] = eventOrder(c["quote"]);
    if (refine::orderedParts(c) != J::array({"running", "jump"}))
        return 12;
    c["order"] = nullptr;
    c["action"] = "口を開ける";
    auto state = refine::stateChange(c);
    if (!state || state->start != "closed" || state->end != "open")
        return 13;
    c["action"] = "口を開けて話す";
    if (refine::stateChange(c))
        return 14;
    c["specified_times"] = J::array();
    c["target"] = "箱";
    c["action"] = "画面右の床に落ちる";
    auto req = vertical::parse(c);
    if (!req || req->side != 1 || req->surface != "床")
        return 15;
    c["specified_times"] = {"1.0"};
    if (vertical::parse(c))
        return 16;
    c["specified_times"] = J::array();
    c["action"] = "身を低くする";
    if (!vertical::parse(c) || !vertical::parse(c)->body)
        return 17;
    c["action"] = "身を低くして歩く";
    if (vertical::parse(c))
        return 18;
    auto ids2 = vertical::window(x, 39, .4, .1);
    if (ids2.empty() || *ids2.begin() != 35 || *ids2.rbegin() != 41)
        return 19;
    vector<pose::Sample> seq;
    for (int i = 0; i < 5; ++i)
        seq.push_back({i, {{.2, .6 - .04 * i, .14, .23, 0, 0}, {.68, .5, .14, .21, 0, 0}}});
    auto lower = vertical::lowering(x, seq);
    if (!lower || lower->slot || lower->first || lower->last != 4)
        return 20;
    auto backup = seq;
    for (int i = 0; i < 5; ++i)
        seq[i].faces[1].y -= .04 * i;
    if (vertical::lowering(x, seq))
        return 21;
    seq = backup;
    seq[2].faces.clear();
    if (vertical::lowering(x, seq))
        return 22;
    seq = backup;
    swap(seq[2].faces[0], seq[2].faces[1]);
    if (vertical::lowering(x, seq))
        return 23;
    trajectory::View base{};
    vector<optional<vertical::Front>> path;
    for (int h : {0, 14, 28, 42, 54, 54, 54}) {
        auto frame = base;
        for (int y = 0; y < h; ++y)
            fill_n(frame.luma.begin() + y * trajectory::width + 80, 28, 160);
        path.push_back(vertical::measure(base, frame));
    }
    auto drop = vertical::landing(path);
    if (!drop || drop->contact != 4 || drop->begin != 1 || drop->end != 6 || drop->side != 1)
        return 24;
    auto normal = path;
    reverse(path.begin(), path.end());
    if (vertical::landing(path))
        return 25;
    path = normal;
    path[5]->y -= .2;
    if (vertical::landing(path))
        return 26;
    path = normal;
    path[3]->x -= .3;
    if (vertical::landing(path))
        return 27;
}
