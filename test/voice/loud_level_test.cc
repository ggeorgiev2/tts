#include "marked_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    return tts::internal::SpeakMarked(Shared(), text, options);
}

TEST(VoiceTest, ALoudLevelStaysWithinFullScale) {
    const tts::Speech speech = Say("<level from=\"4\">Nothing is baked.</level>", Voice("bella"));
    float peak = 0.0f;
    for (float sample : speech.samples) {
        peak = std::max(peak, std::abs(sample));
    }
    EXPECT_LE(peak, 1.0f);
    EXPECT_GT(peak, 0.9f);
}

}  // namespace
