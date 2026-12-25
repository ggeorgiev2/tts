#include "joined_speech.h"
#include "marked_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    return tts::internal::SpeakJoined(
        text, options, [](std::string_view part, const tts::SpeakOptions& voice, double* reading) {
            return tts::internal::SpeakMarked(speaker, std::string(part), voice, reading);
        });
}

TEST(VoiceTest, AHoldInsideAVoiceSpanIsHeld) {
    const tts::Speech speech = Say(
        "Yes. <voice like=\"george\">Late, <hold seconds=\"0.5\">uh</hold> tired.</voice>", Voice("heart"));
    ASSERT_EQ(speech.holds.size(), 1u);
    EXPECT_EQ(speech.words[speech.holds[0].word].text, "uh");
}

}  // namespace
