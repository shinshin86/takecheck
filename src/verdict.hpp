#pragma once
#include "take.hpp"

inline string aggregate(const vector<string> &states) {
    if (find(states.begin(), states.end(), "mismatch") != states.end())
        return "mismatch";
    if (all_of(states.begin(), states.end(), [](auto &v) { return v == "unknown"; }))
        return "unknown";
    if (all_of(states.begin(), states.end(), [](auto &v) { return v == "match"; }))
        return "match";
    return "review";
}
inline bool containsAny(const string &s, initializer_list<string_view> words) {
    for (auto w : words)
        if (s.find(w) != string::npos)
            return true;
    return false;
}
// In a quick check there is no second visual pass. A pose alone is weak
// evidence for a change. Only use these cues to abstain, never to confirm.
inline bool motionVerb(const string &q, const string *reason = nullptr) {
    // A missing cue in a short answer can cost recall, but a different
    // movement in the same shot is no support for the requested one.
    auto unsupported = [&](initializer_list<string_view> verbs, initializer_list<string_view> cues) {
        return containsAny(q, verbs) && (!reason || !containsAny(*reason, cues));
    };
    return unsupported({"上げる", "立ち上が", "浮く"}, {"上が", "上げ", "立ち", "浮", "上昇"}) ||
           unsupported({"下げる", "沈める", "沈む", "しゃがむ", "座る"},
                       {"下が", "下げ", "下ろ", "沈", "低く", "屈", "かが", "しゃが", "座"}) ||
           unsupported({"落ちる", "倒れる"}, {"落ち", "落下", "倒", "転倒"}) ||
           unsupported({"拭く", "ぬぐう"}, {"拭", "ぬぐ", "擦", "こす"}) ||
           unsupported({"ぶつか", "衝突する"}, {"ぶつ", "衝突", "接触", "当た", "激突"}) ||
           unsupported({"緩める", "離れる"}, {"緩", "ゆる", "離", "遠ざ", "ほど"}) ||
           unsupported({"閉じる"}, {"閉", "つぶ"}) || unsupported({"開く"}, {"開", "ひら"}) ||
           unsupported({"近づ"}, {"近づ", "接近", "寄"}) ||
           unsupported({"振る", "回す"}, {"振", "回", "揺"}) ||
           unsupported({"飛び", "跳ぶ"}, {"飛", "跳"}) ||
           unsupported({"曲げる"}, {"曲", "屈"}) || unsupported({"伸ばす"}, {"伸", "のば"});
}
inline void guardAction(J &c) {
    if (c.at("verdict") != "match")
        return;
    const auto &q = c.at("quote").get_ref<const string &>();
    const auto &r = c.at("reason").get_ref<const string &>();
    if ((c.at("frames").size() < 2 && motionVerb(q)) || motionVerb(q, &r)) {
        c["verdict"] = "review";
        c["reason"] = "動作の前後を裏付ける根拠が足りません";
    } else if ((containsAny(q, {"抱え", "抱き", "抱く"}) && !containsAny(r, {"抱", "支え", "腕を回"})) ||
               (containsAny(q, {"掴む", "つかむ", "握る"}) && !containsAny(r, {"掴", "つか", "握"}))) {
        c["verdict"] = "review";
        c["reason"] = "指定された手や腕の使い方を確認できません";
    }
}
inline vector<string> clauses(const string &prompt) {
    vector<string> items;
    size_t start = 0;
    auto add = [&](size_t pos) {
        auto part = prompt.substr(start, pos - start);
        auto a = part.find_first_not_of(" \n\r\t");
        if (a != string::npos)
            items.push_back(part.substr(a, part.find_last_not_of(" \n\r\t") - a + 1));
    };
    for (size_t i = 0; i < prompt.size(); i++) {
        for (string_view sep : {"。", "！", "？", "；", ";", "\n", ". ", "、"}) {
            if (prompt.compare(i, sep.size(), sep) == 0) {
                add(i);
                i += sep.size() - 1;
                start = i + 1;
                break;
            }
        }
    }
    add(prompt.size());
    return items;
}

// Resolve anchors before asking the model. A time outside the presentation
// timeline must never fall back to a nearby frame or a different shot.
inline bool continuousClaim(const string &q) {
    return containsAny(q, {"ずっと", "常に", "終始", "一度も", "最後まで", "全編", "全区間", "全フレーム",
                           "全コマ", "throughout", "always", "never", "entire time"});
}
// Spatial origins are not a pair of events. Keep colour transitions such
// as "赤から青" available for the all-frame colour check.
inline J eventOrder(const string &q) {
    for (string_view marker : {"の後に", "の前に", "の次に", " then ", " after ", " before ", "から"}) {
        auto pos = q.find(marker);
        while (pos != string::npos && pos + marker.size() < q.size()) {
            auto left = q.substr(0, pos);
            bool origin = false;
            if (marker == "から")
                for (string_view suffix : {"後ろ", "背後", "前方", "後方", "右", "左", "手前", "奥", "横", "下", "上"})
                    origin |= left.ends_with(suffix);
            if (pos && !origin)
                return J::array({left, string(marker), q.substr(pos + marker.size())});
            pos = q.find(marker, pos + marker.size());
        }
    }
    return nullptr;
}
// A missing step in a sampled sequence cannot prove that it never
// happened. Exact anchors and measured colour runs are checked separately.
inline void guardSampledEvidence(J &c, size_t viewed, size_t total, bool anchored = false) {
    if (viewed >= total || (c["verdict"] != "mismatch" && c["verdict"] != "match"))
        return;
    const auto &text = c.at("quote").get_ref<const string &>();
    const bool continuous = continuousClaim(text);
    if (continuousClaim(c.at("reason").get_ref<const string &>()) ||
        (c["verdict"] == "match" && (c["negative"] == true || continuous))) {
        c["verdict"] = "review";
        c["reason"] = "間引いたコマだけでは区間全体を保証できません";
    } else if (c["verdict"] == "mismatch" && c["negative"] == false && !continuous &&
               c["camera"] == false && !anchored) {
        c["verdict"] = "review";
        c["reason"] = "観察したコマだけでは他の時点での発生を否定できません";
    }
}
inline vector<string> secondsIn(const string &q) {
    vector<string> out;
    for (size_t j = 0; j < q.size();) {
        auto begin = q.find_first_of("0123456789", j);
        if (begin == string::npos)
            break;
        auto end = q.find_first_not_of("0123456789.", begin);
        if (end == string::npos)
            break;
        if ((q.compare(end, 3, "秒") == 0 && q.compare(end, 6, "秒間") != 0) ||
            (q[end] == 's' && (end + 1 == q.size() || !isalpha((unsigned char)q[end + 1])))) {
            if (begin && q[begin - 1] == '-')
                --begin;
            out.push_back(q.substr(begin, end - begin));
        }
        j = end + 1;
    }
    return out;
}
inline set<int> anchorFrames(const Index &x, const string &q, const vector<string> &times) {
    set<int> required;
    for (auto &t : times)
        required.insert(x.atTime(t));
    if (containsAny(q, {"先頭フレーム", "先頭のフレーム", "最初のフレーム", "先頭のコマ", "最初のコマ",
                        "first frame"}))
        required.insert(0);
    if (containsAny(q, {"最終フレーム", "最終コマ", "最後のフレーム", "最後のコマ", "最後は", "最後まで",
                        "last frame", "final frame"}))
        required.insert(x.size() - 1);
    return required;
}
