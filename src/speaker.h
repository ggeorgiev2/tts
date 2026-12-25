// Plain speech: text or phonemes in one voice, every word timed. No marks, no change of voice, and
// the engine's own silence still around it.
#ifndef TTS_SRC_SPEAKER_H_
#define TTS_SRC_SPEAKER_H_

#include "g2p.h"
#include "kokoro_model.h"
#include "tts/tts.h"
#include "voices.h"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace tts::internal {

/// A voice of the inventory, ready to speak: its blended style, the engine's pace and the
/// steps to run on the samples afterwards (the voice's own, then the effect's).
struct Made {
    const VoiceRecipe* voice = nullptr;
    std::vector<float> pack;
    double pace = 1.0;
    std::vector<Step> steps;
    Identity identity;
};

class Speaker {
   public:
    explicit Speaker(const SynthesizerOptions& options);

    const Identity& GetIdentity() const { return model_.GetIdentity(); }
    Made Make(const SpeakOptions& options);
    G2p& G2pFor(const Made& made);
    /// `text` as the engine says it, before `made.steps`.
    Speech Read(const std::string& text, const Made& made);
    /// Runs `made.steps` on the samples; every time follows.
    static void Finish(const Made& made, Speech* speech);
    /// Read, then Finish.
    Speech Say(std::string_view text, const SpeakOptions& options);
    Speech SpeakPhonemes(std::string_view phonemes, const SpeakOptions& options);
    void Infer(const std::u32string& phonemes, const std::vector<float>& pack, double speed,
               std::vector<float>* samples, std::vector<long>* durations) {
        model_.Infer(phonemes, pack, speed, samples, durations);
    }

   private:
    SynthesizerOptions options_;
    KokoroModel model_;
    std::mutex mutex_;  // phonemizers
    std::map<std::string, std::unique_ptr<G2p>> g2p_;
};

}  // namespace tts::internal

#endif  // TTS_SRC_SPEAKER_H_
