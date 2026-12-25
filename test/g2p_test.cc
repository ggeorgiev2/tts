// Text to phonemes, against phonemes recorded from the Python stack (misaki 0.9.4 with spaCy and
// espeak-ng 1.52.0): test/g2p_cases.jsonl. Every case must come out the same.
#include "tts/tts.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>

namespace {

std::string Runfile(const char* variable) {
    const char* value = std::getenv(variable);
    EXPECT_NE(value, nullptr) << variable;
    return std::string(std::getenv("TEST_SRCDIR")) + "/" + (value != nullptr ? value : "");
}

tts::PhonemizerOptions Options(const std::string& language, bool espeak = true) {
    tts::PhonemizerOptions options;
    options.language = language;
    options.dictionaries_dir = std::filesystem::path(Runfile("TTS_TEST_US_GOLD")).parent_path().string();
    if (espeak) {
        options.espeak_library = Runfile("TTS_TEST_ESPEAK_LIBRARY");
        options.espeak_data = std::filesystem::path(Runfile("TTS_TEST_ESPEAK_PHONTAB")).parent_path().string();
    }
    return options;
}

std::string Say(tts::Phonemizer& phonemizer, const std::string& text) {
    return tts::JoinPhonemes(phonemizer.Phonemize(text));
}

TEST(G2pTest, EveryRecordedCaseMatchesThePythonStack) {
    std::map<std::string, std::unique_ptr<tts::Phonemizer>> phonemizers;
    phonemizers["a"] = tts::MakePhonemizer(Options("en-us"));
    phonemizers["b"] = tts::MakePhonemizer(Options("en-gb"));
    std::ifstream in("test/g2p_cases.jsonl");
    ASSERT_TRUE(in);
    std::string line;
    int cases = 0;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const nlohmann::json row = nlohmann::json::parse(line);
        const std::string text = row.at("text").get<std::string>();
        EXPECT_EQ(Say(*phonemizers.at(row.at("lang").get<std::string>()), text), row.at("phonemes").get<std::string>())
            << text;
        ++cases;
    }
    EXPECT_GE(cases, 40);
}

TEST(G2pTest, GivenPhonemesAndStressAreUsed) {
    const auto phonemizer = tts::MakePhonemizer(Options("en-us", false));
    const auto tokens = phonemizer->Phonemize("[Duval](/duvˈæl/) left.");
    ASSERT_GE(tokens.size(), 3u);
    EXPECT_EQ(tokens[0].text, "Duval");
    EXPECT_EQ(tokens[0].phonemes, "duvˈæl");
    EXPECT_EQ(tokens[0].source, "given");
    EXPECT_EQ(tokens[1].source, "dictionary");
    EXPECT_EQ(Say(*phonemizer, "[Duval](/duvˈæl/) left."), "duvˈæl lˈɛft.");
}

TEST(G2pTest, WithoutEspeakAnUnknownWordIsReportedNotDropped) {
    const auto phonemizer = tts::MakePhonemizer(Options("en-us", false));
    const auto tokens = phonemizer->Phonemize("Call Zyxqvort now.");
    ASSERT_EQ(tokens.size(), 4u);
    EXPECT_EQ(tokens[1].text, "Zyxqvort");
    EXPECT_EQ(tokens[1].source, "unknown");
    EXPECT_TRUE(tokens[1].phonemes.empty());
    EXPECT_EQ(tokens[0].source, "dictionary");
}

TEST(G2pTest, WithEspeakAnUnknownWordIsSpoken) {
    const auto phonemizer = tts::MakePhonemizer(Options("en-us"));
    const auto tokens = phonemizer->Phonemize("Call Zyxqvort now.");
    ASSERT_EQ(tokens.size(), 4u);
    EXPECT_EQ(tokens[1].source, "espeak");
    EXPECT_FALSE(tokens[1].phonemes.empty());
}

TEST(G2pTest, AmericanAndBritishDiffer) {
    const auto us = tts::MakePhonemizer(Options("en-us", false));
    const auto gb = tts::MakePhonemizer(Options("en-gb", false));
    EXPECT_NE(Say(*us, "The water was better."), Say(*gb, "The water was better."));
    EXPECT_THROW(tts::MakePhonemizer(Options("fr-fr", false)), std::runtime_error);
}

}  // namespace
