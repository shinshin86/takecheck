#include "sequence.hpp"
#include <random>
using namespace trajectory;

static View patch(int x, int y, int side = 8) {
    Image img(width, height);
    for (int i = y; i < y + side; ++i)
        for (int j = x; j < x + side; ++j)
            img.pixels[(i * width + j) * 4] = 255;
    View view;
    view.read(img);
    return view;
}
int main() {
    vector<View> views;
    for (int x : {12, 20, 28, 36, 28, 20, 12})
        views.push_back(patch(x, 12));
    auto track = isolated(views, 20);
    if (track["path"].size() != 3 || track["path"][1]["frame"] != 23 ||
        track["summary"] != "赤の領域が右へ移動、次に左へ移動。")
        return 1;
    views[3] = patch(75, 4);
    if (!isolated(views, 0).is_null())
        return 2;
    views = {patch(30, 40), patch(30, 36), patch(30, 32), patch(30, 28)};
    if (isolated(views, 0)["summary"] != "赤の領域が上へ移動。")
        return 3;
    views.back() = patch(0, 0);
    if (!isolated(views, 0).is_null())
        return 4;
    views = {patch(34, 24, 12), patch(33, 23, 14), patch(32, 22, 16)};
    if (isolated(views, 0)["summary"] != "赤の領域が拡大。")
        return 5;
    View a{}, b{};
    mt19937 gen(345);
    for (int y = 24; y < 49; y++)
        for (int x = 30; x < 63; x++)
            b.luma[(y - 4) * width + x + 6] = a.luma[y * width + x] = gen() % 256;
    auto m = compare(a, b);
    if (m.regions.empty() || m.regions.front().support < 6 ||
        abs(m.regions.front().dx * width - 6) > .1 || abs(m.regions.front().dy * height + 4) > .1)
        return 6;
    if (!compare(a, a).regions.empty())
        return 7;
    b.luma.fill(220);
    auto cut = compare(a, b);
    if (cut.score < .24 || !cut.regions.empty())
        return 8;
    Index index;
    for (int i = 0; i < 240; ++i)
        index.frames.push_back({i / 3, 24, 1, 24, i, 0});
    for (int n = 1; n <= 240; ++n) {
        vector<Change> changes(n);
        int peak = n / 3;
        changes[peak].score = .6;
        auto ids = choose(index, 0, changes);
        if (int(ids.size()) != min(n, 5) || ids.front() != 0 || ids.back() != n - 1 ||
            adjacent_find(ids.begin(), ids.end(), greater_equal<>()) != ids.end() ||
            find(ids.begin(), ids.end(), peak) == ids.end())
            return 9;
    }
    vector<View> pair;
    for (int k = 0; k < 9; ++k) {
        auto view = patch(10 + k * 5, 12);
        view.colors[4] = patch(95 - k * 5, 45).colors[0];
        view.background -= view.colors[4].n;
        pair.push_back(view);
    }
    auto both = isolated(pair, 10);
    if (both["regions"].size() != 2 ||
        both["summary"] != "赤の領域が右へ移動。青の領域が左へ移動。")
        return 10;
    auto sampled = sampledMotion(pair, array{1, 3, 8, 14, 18, 24, 26, 31, 36});
    if (sampled["description"] != both["summary"] || sampled["regions"][0]["path"][1]["frame"] != 36 ||
        sampled["regions"][1]["path"][0]["frame"] != 1)
        return 21;
    pair[4].colors[4] = {};
    if (!isolated(pair, 10).is_null())
        return 11;

    View u{}, v{};
    for (int y = 24; y < 46; ++y)
        for (int x = 15; x < 39; ++x) {
            int p = y * width + x;
            v.luma[p + 5] = u.luma[p] = gen() % 256;
            v.luma[p + 70 - 6] = u.luma[p + 70] = gen() % 256;
        }
    auto opposing = compare(u, v);
    if (!any_of(opposing.regions.begin(), opposing.regions.end(), [](auto f) { return f.dx > .03; }) ||
        !any_of(opposing.regions.begin(), opposing.regions.end(), [](auto f) { return f.dx < -.03; }))
        return 12;
    vector<Change> motion(6, opposing);
    motion[3] = cut;
    auto paths = follow(motion);
    if (paths.size() < 4 || any_of(paths.begin(), paths.end(), [](auto &p) { return p.steps > 2; }))
        return 13;

    View pan{}, next{};
    for (int y = 1; y < height; ++y)
        for (int x = 0; x < width - 2; ++x)
            next.luma[(y - 1) * width + x + 2] = pan.luma[y * width + x] = 70 + gen() % 100;
    auto global = compare(pan, next);
    if (global.regions.empty() || !global.regions.front().compensated || global.regions.front().magnitude() > .001)
        return 14;
    View red{}, blue{};
    red.colors[0].n = blue.colors[4].n = trajectory::size;
    if (difference(red, blue) <= .24)
        return 15;
    vector<View> flash(15, View{});
    flash[6].luma.fill(235);
    flash[7] = flash[6];
    vector<Change> changes(flash.size());
    for (size_t i = 1; i < flash.size(); ++i)
        changes[i] = compare(flash[i - 1], flash[i]);
    auto bursts = excursions(index, 10, flash, changes);
    if (bursts.size() != 1 || bursts[0].first != 16 || bursts[0].peak != 16 || bursts[0].last != 18)
        return 16;

    // A grey patch moving over texture has no distinctive hue. Its centre
    // moves in image coordinates even when the timestamps are irregular.
    View texture{};
    for (auto &p : texture.luma)
        p = 32 + gen() % 60;
    vector<View> moving;
    const array frames{2, 4, 9, 10, 15, 23, 25};
    for (int left : {5, 28, 51, 74, 51, 28, 5}) {
        auto pic = texture;
        for (int y = 12; y < 25; ++y)
            fill_n(pic.luma.begin() + y * width + left, 14, 205);
        moving.push_back(pic);
    }
    auto measured = foreground(moving, frames);
    if (measured["description"] != "右へ移動、次に左へ移動" ||
        measured["path"][3]["frame"] != 10 || measured["path"].size() != frames.size())
        return 17;
    moving[3] = texture;
    if (!foreground(moving, frames).is_null())
        return 18;
    moving[3].luma.fill(255);
    if (!foreground(moving, frames).is_null())
        return 19;
    fill(moving.begin(), moving.end(), texture);
    if (!foreground(moving, frames).is_null())
        return 20;
}
