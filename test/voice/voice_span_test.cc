#include "joined_speech.h"
#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static tts::internal::Speaker speaker(ModelOptions());
    return tts::internal::SpeakJoined(text, options, [](std::string_view part, const tts::SpeakOptions& voice, double*) {
        return speaker.Say(part, voice);
    });
}

TEST(VoiceTest, AReaderPlaysAnotherPersonInATaggedSpan) {
    const std::string plain = "Did you mention that to the gardener? Yes.";
    const std::string tagged =
        "Did you mention that to the gardener? <voice like=\"george\" share=\"0.35\">Yes.</voice>";
    const tts::Speech whole = Say(plain, Voice("heart"));
    const tts::Speech parts = Say(tagged, Voice("heart"));
    EXPECT_EQ(parts.identity.voice, "heart@1 | heart@1~george@1:0.35 | parts@1");
    // Every word, in order, its times rising across the join, the pause where the voice changes.
    ASSERT_EQ(parts.words.size(), whole.words.size());
    for (std::size_t i = 0; i < parts.words.size(); ++i) {
        EXPECT_EQ(parts.words[i].text, whole.words[i].text);
        EXPECT_LE(parts.words[i].end, parts.Seconds() + 1e-9);
        if (i > 0) {
            EXPECT_GE(parts.words[i].start, parts.words[i - 1].end - 1e-9);
        }
    }
    EXPECT_GE(parts.words.back().start - parts.words[parts.words.size() - 2].end,
              tts::kVoiceChangePauseSeconds - 1e-9);
    // The engine's own silence at the join is trimmed: the clip is barely longer than the text
    // said in one voice, not a second of silence longer per change.
    EXPECT_LT(parts.Seconds(), whole.Seconds() + tts::kVoiceChangePauseSeconds + 0.6);
    EXPECT_EQ(Say(tagged, Voice("heart")).samples, parts.samples);
}

}  // namespace
