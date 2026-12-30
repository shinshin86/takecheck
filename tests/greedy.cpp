#include "greedy.hpp"
#include <random>
#include <vector>

int main() {
    std::mt19937 rng(903);
    for (int n : {1, 32, 64, 65, 4096}) {
        std::vector<float> scores(n);
        for (int trial = 0; trial < 100; ++trial) {
            for (auto &v : scores)
                v = float(rng() % 97) - 48;
            auto allowed = [trial](int id) { return (id + trial) % (trial + 1) == 0; };
            auto chosen = greedyPrefix(scores, [&](auto *list) {
                for (size_t i = 0; i < list->size; ++i)
                    if (!allowed(list->data[i].id))
                        list->data[i].logit = -INFINITY;
            });
            int best = LLAMA_TOKEN_NULL;
            for (int i = 0; i < n; ++i)
                if (allowed(i) && (best < 0 || scores[i] > scores[best]))
                    best = i;
            if (chosen != best) {
                if (chosen != LLAMA_TOKEN_NULL || best < 0)
                    return 1;
                int rank = 0;
                for (int i = 0; i < n; ++i)
                    if (scores[i] > scores[best] || (scores[i] == scores[best] && i < best))
                        ++rank;
                if (rank < 64)
                    return 2;
            }
        }
    }
    std::array<float, 65> tied{};
    for (int first : {0, 63, 64}) {
        auto tok = greedyPrefix(tied, [&](auto *list) {
            for (size_t i = 0; i < list->size; ++i)
                if (list->data[i].id < first)
                    list->data[i].logit = -INFINITY;
        });
        if (tok != (first == 64 ? LLAMA_TOKEN_NULL : first))
            return 3;
    }
}
