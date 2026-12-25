#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

TEST(VoiceTest, ParagraphsFollowEachOtherAndWordTimesKeepRising) {
    const tts::Speech speech = Say("First line here.\nSecond line there.", Voice("heart"));
    ASSERT_EQ(speech.words.size(), 6u);
    EXPECT_GT(speech.words[3].start, speech.words[2].end - 1e-9);
    EXPECT_NE(speech.phonemes.find('\n'), std::string::npos);
}

TEST(VoiceTest, AnEmptyTextSaysNothing) {
    const tts::Speech speech = Say("", Voice("heart"));
    EXPECT_TRUE(speech.words.empty());
    EXPECT_TRUE(speech.samples.empty());
}

}  // namespace
