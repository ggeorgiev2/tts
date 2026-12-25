#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

TEST(VoiceTest, TheSameInputGivesTheSameSamples) {
    const tts::Speech a = Say("Nothing on this tray is baked.", Voice("heart"));
    const tts::Speech b = Say("Nothing on this tray is baked.", Voice("heart"));
    EXPECT_EQ(a.samples, b.samples);
}

}  // namespace
