#include "motion.hpp"
#include <random>
int main() {
    constexpr int w = 96, h = 54;
    array<uint8_t, w * h> a{}, b{};
    if (!motion::estimate(a.data(), b.data(), w, h)["reason"].is_string())
        return 1;
    mt19937 rng(2485);
    for (auto &p : a)
        p = rng() % 256;
    auto fixed = motion::estimate(a.data(), a.data(), w, h);
    if (fixed["scale"] != 1.0 || fixed["dx"] != 0 || fixed["dy"] != 0)
        return 2;
    for (int y = 1; y < h; y++)
        for (int x = 0; x < w - 2; x++)
            b[(y - 1) * w + x + 2] = a[y * w + x];
    for (int y = 12; y < 36; y++)
        for (int x = 30; x < 70; x++)
            b[y * w + x] = 0;
    auto shift = motion::estimate(a.data(), b.data(), w, h);
    if (abs(shift["dx"].get<double>() - 2) > .05 || abs(shift["dy"].get<double>() + 1) > .05)
        return 3;
    vector<motion::Point> points;
    for (double x : {-10., 0., 10.})
        for (double y : {-5., 0., 5.})
            points.push_back({x, y, x * 1.1 - y * .1 + 2, x * .1 + y * 1.1 - 1});
    auto fit = motion::fit(points);
    if (abs(fit.a - 1.1) > 1e-6 || abs(fit.b - .1) > 1e-6)
        return 4;
}
