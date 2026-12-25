// Changes to the sound after the engine made it.
#ifndef TTS_SRC_HOLD_H_
#define TTS_SRC_HOLD_H_

#include "tts/tts.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace tts::internal {

/// The sounding part of a word, in samples: first to last moment above a tenth of the word's own
/// peak, the peak taken in the middle half of [start, end] seconds so a neighbour's never counts.
std::pair<std::size_t, std::size_t> SoundingSpan(const std::vector<float>& samples, int sample_rate, double start,
                                                 double end);
struct HeldSound {
    double own_seconds = 0.0;    // the sounding part as the engine made it
    double seconds = 0.0;        // as it is now
    double added_seconds = 0.0;  // how much longer the clip is
    double at_seconds = 0.0;     // where the change starts: everything after shifts by added_seconds
    double factor = 1.0;         // how many times longer the drawn-out middle of the sound is
    bool clamped = false;        // `seconds` would have taken it past kMaxHoldFactor
};
/// Lengthens the word between word_start and word_end (seconds) in place until its sounding part
/// lasts `seconds`, one voice period at a time: each output period is a blend of two neighbouring
/// source periods. Never past `max_factor` (at most kMaxHoldFactor). The same arguments give the same samples.
HeldSound HoldSound(std::vector<float>* samples, int sample_rate, double word_start, double word_end, double seconds,
                    std::uint32_t seed, double max_factor = kMaxHoldFactor);
/// Scales [start, end] seconds by a gain going from `from` to `to`, eased in and out over 60 ms.
void ChangeLevel(std::vector<float>* samples, int sample_rate, double start, double end, double from, double to);

}  // namespace tts::internal

#endif  // TTS_SRC_HOLD_H_
