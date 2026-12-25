#include "speaker.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

TEST(VoiceTest, PhonemesCanBeSpokenAsGiven) {
    const tts::Speech speech = Shared().SpeakPhonemes("həlˈO wˈɜɹld.", Voice("heart"));
    EXPECT_GT(speech.Seconds(), 0.5);
    EXPECT_TRUE(speech.words.empty());
    EXPECT_THROW(Shared().SpeakPhonemes(std::string(600, 'a'), Voice("heart")), std::runtime_error);
}

}  // namespace
