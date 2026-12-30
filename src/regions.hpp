#pragma once
#include "take.hpp"
#include <array>

namespace regions {
constexpr int width = 96, height = 54;
using Plane = array<uint8_t, width * height>;

// All matching uses the decoder's luma plane. Apply the track's display
// transform to positions and vectors exactly once when exporting.
struct Vector {
    double x = 0, y = 0;
    Vector operator+(Vector q) const { return {x + q.x, y + q.y}; }
    Vector operator-(Vector q) const { return {x - q.x, y - q.y}; }
    Vector operator*(double k) const { return {x * k, y * k}; }
    double dot(Vector q) const { return x * q.x + y * q.y; }
    double length() const { return sqrt(dot(*this)); }
};
struct Display {
    Vector horizontal{1, 0}, vertical{0, 1}, origin{};
    Vector map(Vector p) const { return horizontal * (p.x / width) + vertical * (p.y / height); }
};
struct Observation {
    Vector center, screen, relative;
    int support;
    bool compensated;
};
struct Segment {
    int first, last, peak, steps = 0, votes = 0;
    Observation tip;
    Vector start, screen{}, relative{};
    double weight = 0, top = 0;
    // Thin long tracks in place, retaining their first and last positions.
    array<pair<int, Vector>, 9> path{};
    int count = 0, stride = 1;
    void record(int frame, Vector p) {
        if (count == 9) {
            for (int i = 1; i <= 4; ++i)
                path[i] = path[2 * i];
            stride *= 2;
            count = 5;
        }
        if (steps % stride == 0)
            path[count++] = {frame, p};
    }
    double rank() const { return relative.length() * min(8., double(votes) / steps); }
};
class Tracker {
    Plane anchor{};
    int from = -1;
    double exposure = 0;
    vector<Segment> live, best;
    void close(const Segment &s);
    void advance(const Index &x, int frame, span<const Observation> observations);
  public:
    void push(const Index &x, int frame, const Plane &pixels);
    J finish(const Index &x, Display display);
};
void selectFrames(const Index &x, set<int> &frames);
void guard(const Index &x, J &check);
} // namespace regions
