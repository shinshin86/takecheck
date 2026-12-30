#include "verdict.hpp"
int main() {
    vector<string> states{"match", "mismatch", "review", "unknown"};
    for (auto &a : states)
        for (auto &b : states)
            for (auto &c : states) {
                vector<string> v{a, b, c};
                string want = a == "mismatch" || b == "mismatch" || c == "mismatch" ? "mismatch"
                              : a == b && a == c                                    ? a
                                                                                    : "review";
                if (aggregate(v) != want)
                    return 1;
            }
    if (clauses("背景は赤。白い点が動く。").size() != 2)
        return 2;
    if (!clauses(" \n ").empty())
        return 3;
    if (secondsIn("0.125秒と2sの間") != vector<string>{"0.125", "2"} || !secondsIn("3秒間").empty() ||
        secondsIn("-1秒") != vector<string>{"-1"})
        return 4;
    if (!continuousClaim("背景が最後まで白い") || !continuousClaim("常に表示") ||
        continuousClaim("最後は白い"))
        return 5;
    Index x;
    x.frames = {{100, 1000, 20, 1000, 0, 0}, {120, 1000, 110, 1000, 1, 0}, {230, 1000, 50, 1000, 2, 0}};
    if (anchorFrames(x, "最後のフレーム", {}) != set<int>{2} ||
        anchorFrames(x, "first frame", {}) != set<int>{0} ||
        anchorFrames(x, "", {"0.019999", "0.02", "0.129999"}) != set<int>{0, 1})
        return 6;
    try {
        anchorFrames(x, "", {"0.18"});
        return 7;
    } catch (const Error &e) {
        if (e.code != "time_out_of_range")
            return 8;
    }
    if (!eventOrder("建物の後ろから人が出る").is_null() ||
        eventOrder("扉を開けてから部屋に入る") != J::array({"扉を開けて", "から", "部屋に入る"}) ||
        eventOrder("赤から青") != J::array({"赤", "から", "青"}))
        return 9;
    J check = {{"quote", "箱を置いてから立つ"}, {"order", eventOrder("箱を置いてから立つ")},
               {"verdict", "mismatch"}, {"reason", "常に立っている"}, {"negative", false}, {"camera", false}};
    guardSampledEvidence(check, 4, 60);
    if (check["verdict"] != "review")
        return 10;
    check["verdict"] = "mismatch";
    check["reason"] = "座ったまま";
    guardSampledEvidence(check, 6, 60);
    if (check["verdict"] != "review")
        return 11;
    check["verdict"] = "mismatch";
    check["quote"] = "最後のコマで立っている";
    check["reason"] = "座っている";
    guardSampledEvidence(check, 1, 60, true);
    if (check["verdict"] != "mismatch")
        return 12;
    check["quote"] = "全編で立っている";
    guardSampledEvidence(check, 2, 60);
    if (check["verdict"] != "mismatch")
        return 13;
    check["verdict"] = "match";
    guardSampledEvidence(check, 2, 60);
    if (check["verdict"] != "review")
        return 14;
    check = {{"quote", "子どもが腕を上げる"}, {"reason", "子どもが立っている"},
             {"frames", {3, 8}}, {"verdict", "match"}};
    guardAction(check);
    if (check["verdict"] != "review")
        return 15;
    check["verdict"] = "match";
    check["reason"] = "腕が上がった";
    guardAction(check);
    if (check["verdict"] != "match")
        return 16;
    check["frames"] = {3};
    guardAction(check);
    if (check["verdict"] != "review")
        return 17;
    check["frames"] = {3, 8};
    check["verdict"] = "match";
    check["reason"] = "腕が下がった";
    guardAction(check);
    if (check["verdict"] != "review")
        return 18;
    check["quote"] = "子どもが犬を抱えている";
    check["reason"] = "子どもが犬の首輪を握っている";
    check["verdict"] = "match";
    guardAction(check);
    if (check["verdict"] != "review")
        return 19;
}
