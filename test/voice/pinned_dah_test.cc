#include "kokoro.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static const std::unique_ptr<tts::Synthesizer> engine = tts::internal::MakeKokoro(ModelOptions());
    return engine->Speak(text, options);
}

// Pinned (see README, "Pinned sounds"): a plain skip at the end of a span in another person's
// voice: dah five times, muttered, in the blend, at the reading's loudness.
TEST(VoiceTest, PinnedPlainSkipAtTheEndOfAnotherPersonsVoice) {
    if (!kPinnedPlatform) {
        GTEST_SKIP() << "pinned sounds are compared on macOS on Apple silicon only (README, \"Pinned sounds\")";
    }
    const std::string text =
        "What did the keeper ask you to do? <voice like=\"george\" share=\"0.35\">He asked me to walk down to "
        "the harbour and find out from the ferryman whether the last boat had left, and if it had, <skip "
        "type=\"plain\" word=\"dah\" repetitions=\"5\">to come straight back before the lamps were lit.</skip>"
        "</voice>";
    const tts::Speech speech = Say(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "plain");
    EXPECT_EQ(skip.word, "dah");
    EXPECT_EQ(skip.repetitions, 5);
    EXPECT_EQ(skip.phonemes, "dˌʌdˌʌdˌʌdˌʌdˈʌ");
    const double pace = (skip.filler_end - skip.filler_start) / 5;
    EXPECT_NEAR(pace, 0.18, 0.03);
    const double level = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) /
                            RmsBetween(speech, std::max(0.0, skip.start - 2.0), skip.start));
    EXPECT_NEAR(level, 0.0, 4.0);
    EXPECT_EQ(speech.samples.size(), 224401u);
    EXPECT_EQ(Fingerprint(speech.samples), 5848684732501411624ull);
}

}  // namespace
