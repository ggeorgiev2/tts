// The output formats, of a speech made by hand.
#include "tts/tts.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

namespace {

TEST(OutputTest, WavJsonAndWebVtt) {
    tts::Speech speech;
    speech.samples.assign(24000, 0.1f);
    speech.words = {{"Nothing", 0.1, 0.4}, {"is", 0.4, 0.5}, {"baked", 0.5, 0.9}};
    speech.identity.engine = "kokoro";
    const std::string wav = tts::ToWav(speech);
    EXPECT_EQ(wav.substr(0, 4), "RIFF");
    EXPECT_EQ(wav.size(), 44 + speech.samples.size() * 2);
    const nlohmann::json json = nlohmann::json::parse(tts::ToJson(speech));
    EXPECT_EQ(json.at("words").size(), 3u);
    EXPECT_EQ(json.at("words")[0].at("text"), "Nothing");
    EXPECT_EQ(json.at("identity").at("engine"), "kokoro");
    EXPECT_EQ(tts::ToWebVtt(speech).substr(0, 6), "WEBVTT");
}

TEST(OutputTest, TheJsonReportsHoldsAndSkips) {
    tts::Speech speech;
    speech.words = {{"uh", 0.1, 0.4}};
    speech.holds.push_back({});
    speech.skips.push_back({});
    const nlohmann::json json = nlohmann::json::parse(tts::ToJson(speech));
    EXPECT_EQ(json.at("holds").size(), 1u);
    EXPECT_EQ(json.at("skips").size(), 1u);
}

}  // namespace
