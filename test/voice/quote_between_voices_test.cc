#include "joined_speech.h"
#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    return tts::internal::SpeakJoined(text, options, [](std::string_view part, const tts::SpeakOptions& voice, double*) {
        return speaker.Say(part, voice);
    });
}

TEST(VoiceTest, AQuoteOrDashLeftBetweenVoicesDoesNotMakeThemQuieter) {
    const std::string call = "<voice like=\"george\">Water the roses.</voice>";
    const std::string yes = "<voice like=\"fable\">Yes, at once.</voice>";
    const double quote = Rms(Say("<voice like=\"george\">\u201cWater the roses.</voice>\u201d",
                                            Voice("bella")).samples);
    EXPECT_NEAR(quote / Rms(Say(call, Voice("bella")).samples), 1.0, 0.2);
    const double dash = Rms(Say(call + " \u2014 " + yes, Voice("bella")).samples);
    EXPECT_NEAR(dash / Rms(Say(call + " " + yes, Voice("bella")).samples), 1.0, 0.2);
}

}  // namespace
