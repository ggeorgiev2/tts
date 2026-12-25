// The check: speech from the pinned Kokoro model heard back by stt (Whisper tiny.en) and
// compared with its text.
#include "tts/check.h"
#include "tts/text.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

namespace {

std::string Runfile(const char* variable) {
    const char* value = std::getenv(variable);
    EXPECT_NE(value, nullptr) << variable;
    return std::string(std::getenv("TEST_SRCDIR")) + "/" + (value != nullptr ? value : "");
}

tts::Synthesizer& Voice() {
    static const std::unique_ptr<tts::Synthesizer> synthesizer = [] {
        tts::SynthesizerOptions options;
        options.model_path = Runfile("TTS_TEST_MODEL");
        options.voices_dir = std::filesystem::path(Runfile("TTS_TEST_VOICE")).parent_path().string();
        options.dictionaries_dir = std::filesystem::path(Runfile("TTS_TEST_US_GOLD")).parent_path().string();
        options.espeak_library = Runfile("TTS_TEST_ESPEAK_LIBRARY");
        options.espeak_data = std::filesystem::path(Runfile("TTS_TEST_ESPEAK_PHONTAB")).parent_path().string();
        return tts::MakeSynthesizer(options);
    }();
    return *synthesizer;
}

stt::Recognizer& Ears() {
    static const std::unique_ptr<stt::Recognizer> recognizer = [] {
        stt::RecognizerOptions options;
        options.model_path = Runfile("TTS_TEST_STT_MODEL");
        return stt::MakeRecognizer(options);
    }();
    return *recognizer;
}

tts::Speech Speak(const std::string& text) {
    tts::SpeakOptions options;
    options.voice = "heart";
    return Voice().Speak(text, options);
}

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
