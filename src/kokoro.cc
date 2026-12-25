// The Kokoro engine, put together from its layers, each in its own file and tested on its own:
//   kokoro_model    phonemes to samples (ONNX Runtime)
//   speaker         text in one voice
//   marked_speech   <hold> and <level>
//   skipped_speech  <skip>
//   joined_speech   spans in other voices
//   edges           the silence around the clip
#include "kokoro.h"

#include "edges.h"
#include "joined_speech.h"
#include "marked_speech.h"
#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"

#include <memory>
#include <string>
#include <string_view>

namespace tts::internal {
namespace {

class Kokoro : public Synthesizer {
   public:
    explicit Kokoro(const SynthesizerOptions& options) : speaker_(options), skips_(speaker_) {}

    Identity GetIdentity() const override { return speaker_.GetIdentity(); }

    Speech Speak(std::string_view given, const SpeakOptions& options) override {
        RefuseSkipLevels(given);
        // Each skip learns its place in the whole text before the text is split into voices.
        Speech speech = SpeakJoined(PlaceSkips(given), options,
                                    [&](std::string_view text, const SpeakOptions& voice, double* reading) {
                                        return skips_.Say(text, voice, reading);
                                    });
        TrimEdges(&speech);
        return speech;
    }

    Speech SpeakPhonemes(std::string_view phonemes, const SpeakOptions& options) override {
        return speaker_.SpeakPhonemes(phonemes, options);
    }

   private:
    Speaker speaker_;
    SkipSpeaker skips_;
};

}  // namespace

std::unique_ptr<Synthesizer> MakeKokoro(const SynthesizerOptions& options) {
    return std::make_unique<Kokoro>(options);
}

}  // namespace tts::internal
