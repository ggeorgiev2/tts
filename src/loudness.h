// How loud speech is.
#ifndef TTS_SRC_LOUDNESS_H_
#define TTS_SRC_LOUDNESS_H_

#include <vector>

namespace tts::internal {

/// The RMS of the 20 ms frames that carry sound (louder than a tenth of the loudest), so pauses do
/// not count.
double SpeechLevel(const std::vector<float>& samples);

}  // namespace tts::internal

#endif  // TTS_SRC_LOUDNESS_H_
