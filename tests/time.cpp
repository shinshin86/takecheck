#include "take.hpp"
int main() {
    Index x;
    x.frames = {{900, 1000, 50, 1000, 0, 0},
                {950, 1000, 1, 25, 2, 0},
                {990, 1000, 1, 100, 1, 0},
                {990, 1000, 1, 100, 3, 0},
                {11, 10, 1, 10, 4, 4}};
    if (x.atTime("0") != 0 || x.atTime(".049999999") != 0 || x.atTime("0.05") != 1 || x.atTime(".09") != 3 ||
        x.atTime(".2") != 4)
        return 1;
    for (auto t : {"-1", "1.2", ".100", ".199999999", "0.3", "NaN", "0.0000000001", "."}) {
        try {
            x.atTime(t);
            return 2;
        } catch (const Error &e) {
            if (e.status != 2)
                return 3;
        }
    }
    x.frames = {{0, 24000, 1001, 24000, 0, 0}, {1001, 24000, 1001, 24000, 1, 0}};
    if (x.atTime(".041708333") != 0 || x.atTime(".041708334") != 1)
        return 4;
}
