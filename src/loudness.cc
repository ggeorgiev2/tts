#include "loudness.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace tts::internal {

double SpeechLevel(const std::vector<float>& samples) {
    constexpr std::size_t kFrame = 480;
    std::vector<double> frames;
    for (std::size_t at = 0; at + kFrame <= samples.size(); at += kFrame) {
        double sum = 0.0;
        for (std::size_t i = at; i < at + kFrame; ++i) {
            sum += static_cast<double>(samples[i]) * samples[i];
        }
        frames.push_back(sum / kFrame);
    }
    if (frames.empty()) {
        return 0.0;
    }
    const double loudest = *std::max_element(frames.begin(), frames.end());
    double sum = 0.0;
    std::size_t n = 0;
    for (double energy : frames) {
        if (energy >= loudest * 0.01) {  // a tenth in amplitude
            sum += energy;
            ++n;
        }
    }
    return n > 0 ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
}

}  // namespace tts::internal
