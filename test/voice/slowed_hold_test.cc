#include "marked_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    return tts::internal::SpeakMarked(Shared(), text, options);
}

// The narrator is slowed as a tape is: the lengths a text asks for are those of the finished clip.
TEST(VoiceTest, LengthsAreTheFinishedClipsInASlowedVoice) {
    const tts::Speech held = Say("She was late, <hold seconds=\"0.55\">uh</hold> and tired.", Voice("narrator"));
    ASSERT_EQ(held.holds.size(), 1u);
    EXPECT_FALSE(held.holds[0].clamped);
    EXPECT_NEAR(held.holds[0].seconds, 0.55, 0.02);
}

}  // namespace
