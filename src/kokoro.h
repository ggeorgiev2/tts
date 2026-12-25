// The Kokoro engine, whole.
#ifndef TTS_SRC_KOKORO_H_
#define TTS_SRC_KOKORO_H_

#include "tts/tts.h"

#include <memory>

namespace tts::internal {

std::unique_ptr<Synthesizer> MakeKokoro(const SynthesizerOptions& options);

}  // namespace tts::internal

#endif  // TTS_SRC_KOKORO_H_
