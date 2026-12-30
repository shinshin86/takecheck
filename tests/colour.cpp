#include "colour.hpp"
int main() {
    Index x;
    for (int i = 0; i < 10; i++) {
        x.frames.push_back({i, 25, 1, 25, i, 0});
        x.motion.push_back({{"field_colour", i < 6 ? "緑" : "青"}});
    }
    auto test = [&](string first, string last) {
        J c = {{"negative", false}, {"order", {first, "の後に", last + "が映る"}}};
        if (!colour::check(c, x, {0, 4, 9}))
            return J(nullptr);
        return c;
    };
    auto v = test("緑", "青");
    if (v["verdict"] != "match" || v["frames"] != J::array({5, 6}))
        return 1;
    if (test("青", "緑")["verdict"] != "mismatch")
        return 2;
    if (!test("緑の車", "青い車").is_null())
        return 3;
    x.motion[5]["field_colour"] = "";
    if (test("緑", "青")["verdict"] != "review")
        return 4;
    x.motion[5]["field_colour"] = "赤";
    if (test("緑", "青")["verdict"] != "review")
        return 5;
}
