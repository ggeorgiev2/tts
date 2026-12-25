#include "skip_tags.h"
#include "skipped_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    static tts::internal::SkipSpeaker skips(speaker);
    return skips.Say(tts::internal::PlaceSkips(text), options);
}

// Inside another person's voice the reader keeps playing them through the skip: the skip is in
// the blend, said differently from the reader's own voice.
TEST(VoiceTest, InsideAnotherPersonsVoiceTheSkipIsInTheBlend) {
    const std::string text =
        "Tell him that that path has reopened <skip word=\"dah\">in the North-East; and that</skip> she has "
        "planted seven roses.";
    tts::SpeakOptions played = Voice("bella");
    played.like = "george";
    const tts::Speech own = Say(text, Voice("bella"));
    const tts::Speech blend = Say(text, played);
    ASSERT_EQ(own.skips.size(), 1u);
    ASSERT_EQ(blend.skips.size(), 1u);
    EXPECT_EQ(blend.skips[0].hesitation, own.skips[0].hesitation);
    const auto from = [](const tts::Speech& s) { return static_cast<long>(std::lround(s.skips[0].start * s.sample_rate)); };
    const long n = static_cast<long>(std::lround(std::min(own.skips[0].end - own.skips[0].start,
                                                          blend.skips[0].end - blend.skips[0].start) *
                                                 own.sample_rate)) - 2;
    ASSERT_GT(n, 1000);
    long same = 0;
    for (long i = 0; i < n; ++i) {
        same += blend.samples[static_cast<std::size_t>(from(blend) + i)] ==
                own.samples[static_cast<std::size_t>(from(own) + i)];
    }
    EXPECT_LT(same, n / 2);
    // Around it the voice is the blend.
    EXPECT_NE(blend.samples, own.samples);
    EXPECT_EQ(blend.words.size(), own.words.size());
}

}  // namespace
