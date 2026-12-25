// The Kokoro model itself: phonemes, a style and a pace in; samples and token durations out.
#ifndef TTS_SRC_KOKORO_MODEL_H_
#define TTS_SRC_KOKORO_MODEL_H_

#include "tts/tts.h"
#include "voices.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace tts::internal {

inline constexpr std::size_t kMaxPhonemes = 510;  // the model's context, less the two end tokens

class KokoroModel {
   public:
    explicit KokoroModel(const SynthesizerOptions& options);
    ~KokoroModel();
    /// Everything but the voice.
    const Identity& GetIdentity() const;
    /// The voice files blended by weight: rows of 256 floats, row n the style for n + 1 phonemes.
    std::vector<float> Blend(const std::vector<VoiceFile>& files);
    /// Adds the speech to `samples`. `durations` (optional) is set to the length of each token.
    void Infer(const std::u32string& phonemes, const std::vector<float>& pack, double speed,
               std::vector<float>* samples, std::vector<long>* durations);

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace tts::internal

#endif  // TTS_SRC_KOKORO_MODEL_H_
