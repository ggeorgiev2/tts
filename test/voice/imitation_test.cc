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

TEST(VoiceTest, AReaderPlaysAnotherPerson) {
    // The played person sounds different from the reader saying the same word.
    tts::SpeakOptions played = Voice("heart");
    played.like = "george";
    played.like_share = 0.35;
    EXPECT_NE(Say("Yes.", played).samples, Say("Yes.", Voice("heart")).samples);
    // With no share, a woman's voice takes 35% of a man's.
    played.like_share = 0.0;
    EXPECT_EQ(Say("Yes.", played).identity.voice, "heart@1~george@1:0.35");
    played.like_share = 1.5;
    EXPECT_THROW(Say("Yes.", played), std::runtime_error);
}

}  // namespace
