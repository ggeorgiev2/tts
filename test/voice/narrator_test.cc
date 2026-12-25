#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

TEST(VoiceTest, TheNarratorIsMadeFromTheInventoryAndItsWordsStayInItsAudio) {
    const tts::Speech narrator = Say("Nothing on this tray is baked.", Voice("narrator"));
    EXPECT_EQ(narrator.identity.voice, "narrator@1");
    ASSERT_EQ(narrator.words.size(), 6u);
    EXPECT_LE(narrator.words.back().end, narrator.Seconds() + 1e-9);
    EXPECT_GT(narrator.words.back().end, narrator.Seconds() * 0.7);
    EXPECT_GT(Rms(narrator.samples), 0.02);
    float peak = 0.0f;
    for (float sample : narrator.samples) {
        peak = std::max(peak, std::abs(sample));
    }
    EXPECT_LE(peak, 0.95f + 1e-4f);
    EXPECT_EQ(Say("Nothing on this tray is baked.", Voice("narrator")).samples, narrator.samples);
}

}  // namespace
