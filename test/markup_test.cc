// The markup of a text as the check compares it. Nothing is spoken and nothing is heard.
#include "tts/check.h"

#include <gtest/gtest.h>

#include <string>

namespace {

TEST(MarkupTest, ALinkIsItsWord) {
    EXPECT_EQ(tts::WithoutMarkup("Nora [Phelan](/fˈAlən/) wrote."), "Nora Phelan wrote.");
    EXPECT_EQ(tts::WithoutMarkup("A [record](+1) and [more](-1)."), "A record and more.");
    EXPECT_EQ(tts::WithoutMarkup("See [1] and (two) and [three] (four)."), "See [1] and (two) and [three] (four).");
    EXPECT_EQ(tts::WithoutMarkup("No markup."), "No markup.");
}

TEST(MarkupTest, AWordGivenAsPhonemesSoundsAsTheyRead) {
    stt::Mishearings mishearings;
    const std::string meant = tts::WithoutMarkup("Reported by [Xinhua](/ʃˌɪnhwˈɑ/) today.", &mishearings);
    EXPECT_EQ(meant, "Reported by Xinhua today.");
    // The recognizer writes the name its own way; by sound it is the same word.
    EXPECT_TRUE(stt::CheckText(meant, "Reported by Shinwa today.", mishearings).Ok());
    EXPECT_FALSE(stt::CheckText(meant, "Reported by Shinwa today.").Ok());
}

}  // namespace
