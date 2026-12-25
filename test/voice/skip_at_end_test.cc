#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    static tts::internal::SkipSpeaker skips(speaker);
    return skips.Say(tts::internal::PlaceSkips(text), options);
}

TEST(VoiceTest, ASkipAtTheEndIsPlainAndClosesTheSentence) {
    const tts::Speech speech = Say(
        "We had planted seven white roses at the far end of this other garden; <skip word=\"dah\">that this "
        "garden was reopening in the N.E.</skip>",
        Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    EXPECT_EQ(speech.skips[0].type, "plain");
    EXPECT_EQ(speech.skips[0].place, "end");
    EXPECT_TRUE(speech.skips[0].hesitation.empty());
    EXPECT_EQ(speech.words.back().text, "garden");
    EXPECT_GT(speech.skips[0].filler_start, speech.words.back().end - 1e-6);
}

}  // namespace
