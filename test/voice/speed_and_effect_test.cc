#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

TEST(VoiceTest, SpeedVoiceAndEffectChangeTheSpeech) {
    const tts::Speech normal = Say("Nothing on this tray is baked.", Voice("heart"));
    EXPECT_EQ(normal.identity.voice, "heart@1");
    tts::SpeakOptions fast = Voice("heart");
    fast.speed = 1.5;
    EXPECT_LT(Say("Nothing on this tray is baked.", fast).Seconds(), normal.Seconds() * 0.85);
    // A British voice reads with British rules.
    const tts::Speech george = Say("Nothing on this tray is baked.", Voice("george"));
    EXPECT_NE(george.samples, normal.samples);
    EXPECT_NE(george.phonemes, normal.phonemes);
    // An effect keeps the length and the word times, and changes the sound.
    tts::SpeakOptions deep = Voice("heart");
    deep.effect = "deep";
    const tts::Speech deeper = Say("Nothing on this tray is baked.", deep);
    EXPECT_EQ(deeper.identity.voice, "heart@1+deep@1");
    EXPECT_EQ(deeper.samples.size(), normal.samples.size());
    EXPECT_NE(deeper.samples, normal.samples);
    ASSERT_EQ(deeper.words.size(), normal.words.size());
    EXPECT_DOUBLE_EQ(deeper.words.back().end, normal.words.back().end);
    EXPECT_GT(Rms(deeper.samples), 0.02);
}

}  // namespace
