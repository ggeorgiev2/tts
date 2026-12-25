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

TEST(VoiceTest, SignsAndCurlyQuotesAroundMarksAreNotWords) {
    const tts::Speech euro = Say("He was paid \u20ac5 <hold seconds=\"0.5\">then</hold> left.", Voice("bella"));
    ASSERT_EQ(euro.holds.size(), 1u);
    EXPECT_EQ(euro.words[euro.holds[0].word].text, "then");
    const tts::Speech pound = Say("He was paid \u00a35 <hold seconds=\"0.5\">then</hold> left.", Voice("bella"));
    ASSERT_EQ(pound.holds.size(), 1u);
    EXPECT_EQ(pound.words[pound.holds[0].word].text, "then");
    for (const char* text : {"He said <hold seconds=\"0.6\">\u201cno\u201d</hold> to it.",
                             "He said \u201c<hold seconds=\"0.6\">no</hold>\u201d to it."}) {
        const tts::Speech speech = Say(text, Voice("bella"));
        ASSERT_EQ(speech.holds.size(), 1u) << text;
        EXPECT_EQ(speech.words[speech.holds[0].word].text, "no") << text;
        EXPECT_EQ(speech.words.size(), 5u) << text;  // He said no to it: the quotes are not words
    }
}

}  // namespace
