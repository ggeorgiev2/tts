#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

TEST(VoiceTest, MistakesAreRefusedWithAReason) {
    EXPECT_THROW(Say("Hello.", Voice("no_such_voice")), std::runtime_error);
    EXPECT_THROW(Say("Hello.", Voice("af_heart")), std::runtime_error);  // the engine's name, not ours
    EXPECT_THROW(Say("Hello.", tts::SpeakOptions{}), std::runtime_error);
    tts::SpeakOptions effect = Voice("heart");
    effect.effect = "no_such_effect";
    EXPECT_THROW(Say("Hello.", effect), std::runtime_error);
    tts::SpeakOptions stopped = Voice("heart");
    stopped.speed = 0.0;
    EXPECT_THROW(Say("Hello.", stopped), std::runtime_error);
    // This test is not given espeak-ng, which would guess the word.
    try {
        Say("Call Zyxqvort now.", Voice("heart"));
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("Zyxqvort"), std::string::npos) << e.what();
    }
    tts::SynthesizerOptions missing = ModelOptions();
    missing.model_path = "/no/such/model.onnx";
    EXPECT_THROW(tts::internal::Speaker{missing}, std::runtime_error);
}

}  // namespace
