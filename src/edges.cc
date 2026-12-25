#include "edges.h"

#include "skip_times.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace tts::internal {

void TrimEdges(Speech* speech) {
    std::vector<float>& x = speech->samples;
    if (x.empty() || speech->sample_rate <= 0) {
        return;
    }
    const double sr = speech->sample_rate;
    constexpr double kFaded = 0.00178;  // -55 dBFS
    const auto window = static_cast<std::size_t>(0.01 * sr);
    double said_from = -1.0;
    double said_to = 0.0;
    for (std::size_t at = 0; at < x.size(); at += window) {
        const std::size_t end = std::min(x.size(), at + window);
        double sum = 0.0;
        for (std::size_t i = at; i < end; ++i) {
            sum += static_cast<double>(x[i]) * x[i];
        }
        if (std::sqrt(sum / static_cast<double>(end - at)) >= kFaded) {
            if (said_from < 0.0) {
                said_from = static_cast<double>(at) / sr;
            }
            said_to = static_cast<double>(end) / sr;
        }
    }
    if (said_from < 0.0) {
        return;
    }
    const auto keep = [&](double start, double end) {
        if (end <= said_from) {
            said_from = start;
        }
        if (start >= said_to) {
            said_to = end;
        }
    };
    if (!speech->words.empty()) {
        keep(speech->words.front().start, speech->words.front().end);
        keep(speech->words.back().start, speech->words.back().end);
    }
    for (const Skip& skip : speech->skips) {
        keep(skip.start, skip.end);
    }
    constexpr double kPad = 0.05;
    const auto from = static_cast<std::size_t>(std::max(0.0, std::floor((said_from - kPad) * sr)));
    const auto to = std::min(x.size(), static_cast<std::size_t>(std::ceil((said_to + kPad) * sr)));
    if (from >= to) {
        return;
    }
    x = std::vector<float>(x.begin() + static_cast<long>(from), x.begin() + static_cast<long>(to));
    const double cut = static_cast<double>(from) / sr;
    const double length = speech->Seconds();
    for (Word& word : speech->words) {
        word.start = std::clamp(word.start - cut, 0.0, length);
        word.end = std::clamp(word.end - cut, word.start, length);
    }
    for (Skip& skip : speech->skips) {
        for (double* t : SkipTimes(&skip)) {
            *t = std::clamp(*t - cut, 0.0, length);
        }
    }
}

}  // namespace tts::internal
