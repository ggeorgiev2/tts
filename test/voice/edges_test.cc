#include "edges.h"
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

// The speech starts and ends 50 ms from its first and last sound: the quiet "s" that ends "Yes" has
// faded out before the cut, and no silence is left after it.
TEST(VoiceTest, TheEdgesAreCutWhereTheSoundHasFaded) {
    tts::Speech speech = Say("Did you see the ferry leave? Yes.", Voice("bella"));
    tts::internal::TrimEdges(&speech);
    const double end = speech.Seconds();
    EXPECT_LT(Db(RmsBetween(speech, 0.0, 0.04)), -55.0);
    EXPECT_GT(Db(RmsBetween(speech, 0.05, 0.1)), -55.0);
    EXPECT_LT(Db(RmsBetween(speech, end - 0.04, end)), -55.0);
    EXPECT_GT(Db(RmsBetween(speech, end - 0.075, end - 0.045)), -60.0);
    ASSERT_FALSE(speech.words.empty());
    EXPECT_EQ(speech.words.back().text, "Yes");
    EXPECT_LE(speech.words.back().end, end + 1e-9);
}

}  // namespace
