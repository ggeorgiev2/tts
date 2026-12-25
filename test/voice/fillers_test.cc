#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    static tts::internal::SkipSpeaker skips(speaker);
    return skips.Say(tts::internal::PlaceSkips(text), options);
}

// Every filler at the reading's level: a plain one muttered at about 0.17 s a syllable (yada has
// two to a repetition), a hesitant one at the voice's own pace; two skips in one text each said
// so, and no word ending in a pause.
class FillerTest : public testing::TestWithParam<const char*> {};

TEST_P(FillerTest, IsSaidAtTheReadingsLevel) {
    const char* word = GetParam();
    const std::string text = std::string("Tell the gardener and all his friends that path has gone <skip word=\"") + word +
                             "\" repetitions=\"3\">in the North-East and that</skip> she has carried eight baskets, "
                             "and <skip type=\"plain\" word=\"dah\" repetitions=\"4\">we are walking home</skip> "
                             "now at full speed.";
    const tts::Speech speech = Say(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 2u) << word;
    // The reading's level: its median word.
    std::vector<double> levels;
    for (const tts::Word& w : speech.words) {
        levels.push_back(RmsBetween(speech, w.start, w.end));
    }
    std::sort(levels.begin(), levels.end());
    const double reading = levels[levels.size() / 2];
    for (const tts::Skip& skip : speech.skips) {
        const int syllables = skip.repetitions * (skip.word == "yada" ? 2 : 1);
        const double pace = (skip.filler_end - skip.filler_start) / syllables;
        const bool comma = skip.phonemes.find(',') != std::string::npos;
        if (skip.type == "plain") {
            // A comma's pause inside "yada, yada-yada" is not a syllable: it may lengthen the span.
            EXPECT_GE(pace, 0.14) << skip.word;
            EXPECT_LE(pace, comma ? 0.30 : 0.21) << skip.word;
        } else {
            EXPECT_GE(pace, 0.08) << skip.word;
            EXPECT_LE(pace, 0.35) << skip.word;
        }
        const double under = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) / reading);
        EXPECT_GT(under, -4.0) << skip.word << " " << under;
        EXPECT_LT(under, 2.0) << skip.word << " " << under;
        // The word before the skip ends where the skip (its pause, or the filler) starts.
        for (const tts::Word& w : speech.words) {
            if (w.start < skip.start) {
                EXPECT_LE(w.end, skip.start + 1e-6) << w.text;
            }
        }
    }
    EXPECT_LT(speech.skips[0].end, speech.skips[1].start) << word;
    EXPECT_EQ(speech.skips[1].type, "plain");
}

INSTANTIATE_TEST_SUITE_P(EachWord, FillerTest, testing::Values("dah", "blah", "yada"));

}  // namespace
