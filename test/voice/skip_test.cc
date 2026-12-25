#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    static tts::internal::SkipSpeaker skips(speaker);
    return skips.Say(tts::internal::PlaceSkips(text), options);
}

TEST(VoiceTest, ASkipPassesOverItsWordsWithAHesitationAndAFiller) {
    const std::string text =
        "Ask the gardener and remind him that that path has reopened <skip word=\"dah\">in the North-East; that we "
        "are walking East-North-East, and that</skip> she has planted altogether seven roses.";
    const tts::Speech speech = Say(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "hesitant");
    EXPECT_EQ(skip.place, "middle");
    EXPECT_EQ(skip.hesitation, "uh");
    EXPECT_LE(skip.factor, tts::kMaxSkipHoldFactor + 0.01);
    EXPECT_GE(skip.seconds, skip.own_seconds);
    // The words are the text as read: no skipped word, no hesitation, no filler.
    std::string read;
    for (const tts::Word& word : speech.words) {
        read += word.text + " ";
    }
    EXPECT_EQ(read.find("North"), std::string::npos) << read;
    EXPECT_EQ(read.find("dadada"), std::string::npos) << read;
    EXPECT_EQ(read.find("uh"), std::string::npos) << read;
    // In order: the hesitation, a silent pause of kHesitationPauseSeconds, the filler.
    const auto reopened = std::find_if(speech.words.begin(), speech.words.end(),
                                          [](const tts::Word& w) { return w.text == "reopened"; });
    ASSERT_NE(reopened, speech.words.end());
    EXPECT_GE(skip.start + 1e-6, reopened->end);
    EXPECT_NEAR(skip.pause_start, skip.hesitation_end, 0.07);
    EXPECT_NEAR(skip.pause_end - skip.pause_start, 0.2, 0.001);
    EXPECT_NEAR(skip.filler_start, skip.pause_end, 1e-6);
    EXPECT_NEAR(skip.start, skip.pause_before_start, 1e-6);
    EXPECT_NEAR(skip.pause_before_end - skip.pause_before_start, 0.2, 0.001);
    EXPECT_NEAR(skip.hesitation_start, skip.pause_before_end, 0.07);
    for (const auto& [from, to] : {std::pair{skip.pause_before_start, skip.pause_before_end},
                                   std::pair{skip.pause_start, skip.pause_end}}) {
        const auto first = static_cast<std::size_t>(std::lround(from * speech.sample_rate));
        const auto last = static_cast<std::size_t>(std::lround(to * speech.sample_rate));
        float loudest = 0.0f;
        for (std::size_t i = first + 1; i + 1 < last; ++i) {
            loudest = std::max(loudest, std::abs(speech.samples[i]));
        }
        EXPECT_LT(loudest, 1e-4f);
    }
    EXPECT_GT(skip.filler_end, skip.filler_start);
    EXPECT_LE((reopened + 1)->start, skip.end + 0.6);
    EXPECT_GE((reopened + 1)->start, skip.end);
    EXPECT_EQ((reopened + 1)->text, "she");
    EXPECT_TRUE(speech.holds.empty());
    // The same input gives the same samples.
    EXPECT_EQ(Say(text, Voice("bella")).samples, speech.samples);
}

}  // namespace
