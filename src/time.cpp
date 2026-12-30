#include "take.hpp"
// At most 9 fractional digits, with integer cross-products even at NTSC boundaries.
int Index::atTime(string t) const {
    int64_t num = 0, den = 1;
    bool point = false, digit = false;
    for (char c : t) {
        if (c == '.' && !point) {
            point = true;
            continue;
        }
        if (c < '0' || c > '9' || num > 100000000000000000LL || (point && den >= 1000000000))
            fail(2, "invalid_time", "秒数を小数9桁以内で指定してください");
        digit = true;
        num = num * 10 + c - '0';
        if (point)
            den *= 10;
    }
    if (!digit)
        fail(2, "invalid_time", "秒数が必要です");
    auto a = frames.front();
    // Quoted seconds are relative to the first visible PTS.
    using Wide = __int128;
    auto elapsed = [&](const Stamp &f) -> Wide {
        return (Wide(num) * a.scale + Wide(a.pts) * den) * f.scale - Wide(f.pts) * den * a.scale;
    };
    int lo = 0, hi = size();
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (elapsed(frames[mid]) >= 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    auto f = frames.at(lo - 1);
    // Compare elapsed / (den * a.scale * f.scale) to duration without rounding.
    Wide unit = Wide(den) * a.scale * f.scale;
    Wide e = elapsed(f);
    if (e / unit > f.duration / f.dscale ||
        (e / unit == f.duration / f.dscale && (e % unit) * f.dscale >= Wide(f.duration % f.dscale) * unit))
        fail(2, lo == size() ? "time_out_of_range" : "display_gap", "指定時刻に表示されるコマがありません",
             "動画の終端より前を指定してください");
    return lo - 1;
}
J Index::ref(int i) const {
    auto s = frames.at(i);
    return {{"frame", i},
            {"pts", s.pts},
            {"timescale", s.scale},
            {"duration", s.duration},
            {"duration_timescale", s.dscale},
            {"time_s", time(i)}};
}
