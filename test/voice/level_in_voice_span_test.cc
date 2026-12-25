#include "joined_speech.h"
#include "marked_speech.h"
#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <utility>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    return tts::internal::SpeakJoined(
        text, options, [](std::string_view part, const tts::SpeakOptions& voice, double* reading) {
            return tts::internal::SpeakMarked(speaker, std::string(part), voice, reading);
        });
}

// A level inside a voice span is heard, and it quietens nothing outside its own words.
TEST(VoiceTest, ALevelIsNotUndoneWhereTheVoicesAreMatched) {
    const std::string call = "Water the roses.";
    const auto ends = [](const tts::Speech& s) {  // the levels of "Now listen." and the call
        return std::pair{RmsBetween(s, s.words[0].start, s.words[1].end), RmsBetween(s, s.words[2].start, s.words[4].end)};
    };
    const auto say = [&](const std::string& first, const std::string& second) {
        const tts::Speech s = Say(first + " <voice like=\"george\">" + second + "</voice>", Voice("bella"));
        EXPECT_EQ(s.words.size(), 5u);
        return ends(s);
    };
    const auto quiet = [](const std::string& text) { return "<level from=\"0.5\">" + text + "</level>"; };
    const auto [reader, played] = say("Now listen.", call);
    const auto [reader1, played1] = say("Now listen.", quiet(call));
    EXPECT_NEAR(reader1 / reader, 1.0, 0.02);
    EXPECT_NEAR(played1 / played, 0.5, 0.05);
    const auto [reader2, played2] = say(quiet("Now listen."), call);
    EXPECT_NEAR(reader2 / reader, 0.5, 0.05);
    EXPECT_NEAR(played2 / played, 1.0, 0.05);
}

}  // namespace
