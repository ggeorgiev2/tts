// The check: speech from the pinned Kokoro model heard back by stt (Whisper tiny.en) and
// compared with its text. The one voice test that loads a recognizer.
#include "speaker.h"
#include "test/voice/options.h"
#include "tts/check.h"
#include "tts/text.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>

namespace {

stt::Recognizer& Ears() {
    static const std::unique_ptr<stt::Recognizer> recognizer = [] {
        stt::RecognizerOptions options;
        options.model_path = Runfile("TTS_TEST_STT_MODEL");
        return stt::MakeRecognizer(options);
    }();
    return *recognizer;
}

tts::Speech Speak(const std::string& text) {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker.Say(text, Voice("heart"));
}

TEST(CheckTest, WhatWasSaidIsHeard) {
    const std::string spoken = tts::ToSpeechText("On 16 June 1915 the bridge opened, and 1,500 people came.").spoken;
    const tts::SpeechCheck check = tts::CheckSpeech(Ears(), Speak(spoken), spoken);
    EXPECT_TRUE(check.checked);
    EXPECT_TRUE(check.Ok()) << tts::ToJson(check);
    EXPECT_EQ(check.result.meant_words, 17U);
}

TEST(CheckTest, AWordThatWasNotSaidIsNamedWithItsPlace) {
    const tts::Speech speech = Speak("The teacher thanked the gardener on Tuesday.");
    const tts::SpeechCheck check = tts::CheckSpeech(Ears(), speech, "The teacher thanked the elephant on Tuesday.");
    ASSERT_EQ(check.result.unheard.size(), 1U) << tts::ToJson(check);
    EXPECT_EQ(check.result.unheard[0].word, "elephant");
    EXPECT_EQ(check.result.unheard[0].index, 4U);
    EXPECT_FALSE(check.Ok());
    const nlohmann::json json = nlohmann::json::parse(tts::ToJson(check));
    EXPECT_EQ(json.at("checked"), true);
    EXPECT_EQ(json.at("ok"), false);
    EXPECT_EQ(json.at("unheard").at(0).at("word"), "elephant");
}

TEST(CheckTest, AShortTextCanGoUnchecked) {
    tts::SpeechCheckOptions options;
    options.unchecked_words = 3;
    const tts::SpeechCheck check = tts::CheckSpeech(Ears(), Speak("The Garden Library."), "Something else entirely.", options);
    EXPECT_FALSE(check.checked);
    EXPECT_TRUE(check.Ok());
    EXPECT_EQ(nlohmann::json::parse(tts::ToJson(check)).at("checked"), false);
}

TEST(CheckTest, AWordGivenAsPhonemesIsHeardByItsSound) {
    const std::string spoken = "The report came from [Xinhua](/ʃˌɪnhwˈɑ/) on Tuesday morning.";
    const tts::SpeechCheck check = tts::CheckSpeech(Ears(), Speak(spoken), spoken);
    EXPECT_TRUE(check.Ok()) << tts::ToJson(check);
}

}  // namespace
