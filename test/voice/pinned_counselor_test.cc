#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker.Say(text, options);
}

// Pinned (see README, "Pinned sounds"): the counselor, as he was accepted in this line. He is slowed
// as a tape is, so he takes longer than the voice he is mostly made of, and he is as loud.
TEST(VoiceTest, PinnedCounselor) {
    if (!kPinnedPlatform) {
        GTEST_SKIP() << "pinned sounds are compared on macOS on Apple silicon only (README, \"Pinned sounds\")";
    }
    const std::string text = "The ransom letters say we. If two people took that boy, one of them got away.";
    const tts::Speech speech = Say(text, Voice("counselor"));
    EXPECT_EQ(speech.identity.voice, "counselor@1");
    const tts::Speech lewis = Say(text, Voice("lewis"));
    EXPECT_GT(speech.Seconds(), lewis.Seconds());
    EXPECT_NEAR(Db(Rms(speech.samples) / Rms(lewis.samples)), 0.0, 4.0);
    EXPECT_EQ(speech.samples.size(), 143863u);
    EXPECT_EQ(Fingerprint(speech.samples), 6000516782544091673ull);
}

}  // namespace
