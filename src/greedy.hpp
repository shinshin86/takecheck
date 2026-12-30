#pragma once
#include <llama.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <span>
#include <arm_neon.h>

// Grammar filtering only masks tokens. If a valid candidate is in this
// prefix, the rest of the vocabulary cannot improve the greedy result.
// Break ties by token ID, just like scanning the full logits in order.
template <class Filter>
llama_token greedyPrefix(std::span<const float> logits, Filter filter) {
    // Most unconstrained winners are valid. Reduce four scores at once,
    // then locate the first winner to preserve ties exactly.
    auto maxima = vdupq_n_f32(-INFINITY);
    size_t k = 0;
    for (; k + 4 <= logits.size(); k += 4)
        maxima = vmaxq_f32(maxima, vld1q_f32(logits.data() + k));
    float peak = vmaxvq_f32(maxima);
    for (; k < logits.size(); ++k) {
        if (std::isnan(logits[k]))
            return LLAMA_TOKEN_NULL;
        peak = std::max(peak, logits[k]);
    }
    if (!std::isfinite(peak))
        return LLAMA_TOKEN_NULL;
    auto first = std::find(logits.begin(), logits.end(), peak);
    llama_token_data winner{llama_token(first - logits.begin()), peak, 0};
    llama_token_data_array single{&winner, 1, -1, true};
    filter(&single);
    if (std::isfinite(winner.logit))
        return winner.id;
    constexpr int width = 64;
    std::array<llama_token, width> ids;
    auto all = std::views::iota(llama_token(0), llama_token(logits.size()));
    auto end = std::partial_sort_copy(all.begin(), all.end(), ids.begin(), ids.end(),
                                      [&](llama_token a, llama_token b) {
        return logits[a] == logits[b] ? a < b : logits[a] > logits[b];
    });
    std::array<llama_token_data, width> candidates;
    auto count = size_t(end - ids.begin());
    for (size_t i = 0; i < count; ++i)
        candidates[i] = {ids[i], logits[ids[i]], 0};
    llama_token_data_array list{candidates.data(), count, -1, true};
    filter(&list);
    for (size_t i = 0; i < list.size; ++i)
        if (std::isfinite(list.data[i].logit))
            return list.data[i].id;
    return LLAMA_TOKEN_NULL;
}
