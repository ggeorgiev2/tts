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

// The narrator is slowed as a tape is: the lengths a text asks for are those of the finished clip.
TEST(VoiceTest, LengthsAreTheFinishedClipsInASlowedVoice) {
    const tts::Speech skipped = Say(
        "The path has closed <skip word=\"dah\" repetitions=\"3\">in the North-East</skip> she has finished.", Voice("narrator"));
    ASSERT_EQ(skipped.skips.size(), 1u);
    const tts::Skip& skip = skipped.skips[0];
    EXPECT_NEAR(skip.pause_end - skip.pause_start, 0.2, 0.002);
    EXPECT_NEAR(skip.pause_before_end - skip.pause_before_start, 0.2, 0.002);
    EXPECT_NEAR(skip.seconds, 0.55, 0.02);
}

}  // namespace
