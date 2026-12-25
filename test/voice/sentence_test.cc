#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <string>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker([] {
        tts::SynthesizerOptions options = ModelOptions();
        options.verify_model = true;
        return options;
    }());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) { return Shared().Say(text, options); }

constexpr char kText[] =
    "The quick brown fox jumps over the lazy dog. Tobin left this ladder at the office, and nothing on this tray "
    "is baked.";

TEST(VoiceTest, ASentenceComesOutAsSpeechWithEveryWordTimed) {
    const tts::Speech speech = Say(kText, Voice("heart"));
    EXPECT_EQ(speech.sample_rate, 24000);
    // The Python stack (kokoro 0.9.4, same voice) gave 7.75 s for a text with four other words of as
    // many phonemes (see timing_test).
    EXPECT_NEAR(speech.Seconds(), 7.75, 0.4);
    EXPECT_GT(Rms(speech.samples), 0.02);
    EXPECT_EQ(speech.phonemes,
              "ðə kwˈɪk bɹˈWn fˈɑks ʤˈʌmps ˈOvəɹ ðə lˈAzi dˈɔɡ. tˈɑbɪn lˈɛft ðɪs lˈædəɹ æt ði ˈɔfəs, ænd nˈʌθɪŋ ˌɔn "
              "ðɪs tɹˈA ɪz bˈAkt.");
    ASSERT_EQ(speech.words.size(), 23u);
    EXPECT_EQ(speech.words.front().text, "The");
    EXPECT_EQ(speech.words.back().text, "baked");
    double last = 0.0;
    for (const tts::Word& word : speech.words) {
        EXPECT_GE(word.start, last - 1e-9) << word.text;
        EXPECT_GT(word.end, word.start) << word.text;
        EXPECT_LE(word.end, speech.Seconds() + 1e-9) << word.text;
        last = word.end;
    }
    // "fox" as the Python stack timed it in the same first sentence: 0.9875 to 1.4375 s.
    EXPECT_NEAR(speech.words[3].start, 0.9875, 0.15);
    EXPECT_NEAR(speech.words[3].end, 1.4375, 0.15);
    EXPECT_EQ(speech.identity.engine, "kokoro");
    EXPECT_EQ(speech.identity.model_sha256, "651ea8291843a92276a4a003581a215cb07d15e47dde6fcfb1b768f9a1682054");
}

}  // namespace
