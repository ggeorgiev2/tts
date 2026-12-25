#include "joined_speech.h"
#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    static tts::internal::SkipSpeaker skips(speaker);
    return tts::internal::SpeakJoined(
        tts::internal::PlaceSkips(text), options,
        [](std::string_view part, const tts::SpeakOptions& voice, double* reading) {
            return skips.Say(part, voice, reading);
        });
}

// A skip that is a voice part of its own (only the skip, in the reader's voice) is not levelled
// as speech: it is never the reference, and its filler stays under the voices around it.
TEST(VoiceTest, ASkipAloneBetweenVoicesIsNotLevelledAsSpeech) {
    const std::string voice = "<voice like=\"george\" share=\"0.35\">Yes, I did water them all in the morning.</voice>";
    const tts::Speech alone = Say(voice, Voice("bella"));
    // First: the george part keeps its own level, not the filler's.
    const tts::Speech first = Say(
        "<skip type=\"plain\" word=\"dah\" repetitions=\"3\">and so on and so on</skip> " + voice, Voice("bella"));
    ASSERT_EQ(first.skips.size(), 1u);
    ASSERT_FALSE(first.words.empty());
    const double a = RmsBetween(alone, alone.words.front().start, alone.words.back().end);
    const double b = RmsBetween(first, first.words.front().start, first.words.back().end);
    EXPECT_NEAR(Db(b / a), 0.0, 0.5);
    // Between two voices: the filler is not raised to them.
    const tts::Speech between = Say(
        voice + " <skip type=\"plain\" word=\"dah\" repetitions=\"3\">and so on and so on</skip> "
                "<voice like=\"fable\" share=\"0.35\">No, I never did.</voice>",
        Voice("bella"));
    ASSERT_EQ(between.skips.size(), 1u);
    const tts::Skip& skip = between.skips[0];
    const double filler = RmsBetween(between, skip.filler_start, skip.filler_end);
    const double around = RmsBetween(between, between.words.front().start, between.words.back().end);
    EXPECT_LT(Db(filler / around), -5.0);
}

}  // namespace
