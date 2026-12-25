// The effects and the inventory, on made-up samples: no model.
#include "effects.h"
#include "voices.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr int kRate = 24000;
constexpr double kPi = 3.14159265358979323846;

std::vector<float> Sine(double hz, double seconds, double level = 0.5) {
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<float>(level * std::sin(2.0 * kPi * hz * static_cast<double>(i) / kRate));
    }
    return out;
}

double Rms(const std::vector<float>& samples, std::size_t skip = 0) {
    double sum = 0.0;
    for (std::size_t i = skip; i < samples.size(); ++i) {
        sum += static_cast<double>(samples[i]) * samples[i];
    }
    return std::sqrt(sum / static_cast<double>(samples.size() - skip));
}

// Zero crossings per second, halved: the frequency of a clean tone.
double Frequency(const std::vector<float>& samples) {
    int crossings = 0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        crossings += (samples[i - 1] < 0.0f) != (samples[i] < 0.0f);
    }
    return crossings / 2.0 / (static_cast<double>(samples.size()) / kRate);
}

TEST(EffectsTest, ATapeLowersThePitchAndStretchesTheTimeByItsRate) {
    std::vector<float> samples = Sine(400.0, 1.0);
    const double times = tts::internal::ApplySteps({tts::internal::Tape{0.8}}, kRate, &samples);
    EXPECT_DOUBLE_EQ(times, 1.25);
    EXPECT_NEAR(static_cast<double>(samples.size()), 1.25 * kRate, 2.0);
    EXPECT_NEAR(Frequency(samples), 320.0, 3.0);
    EXPECT_NEAR(Rms(samples, 100), 0.5 / std::sqrt(2.0), 0.01);
    EXPECT_DOUBLE_EQ(tts::internal::PaceOf({tts::internal::Tape{0.8}, tts::internal::Room{0.1}}), 1.25);
}

TEST(EffectsTest, APitchShiftKeepsTheLength) {
    std::vector<float> samples = Sine(300.0, 1.0);
    const double times = tts::internal::ApplySteps({tts::internal::Pitch{0.5}}, kRate, &samples);
    EXPECT_DOUBLE_EQ(times, 1.0);
    EXPECT_EQ(samples.size(), static_cast<std::size_t>(kRate));
    const std::vector<float> middle(samples.begin() + kRate / 4, samples.begin() + 3 * kRate / 4);
    EXPECT_NEAR(Frequency(middle), 150.0, 10.0);
}

TEST(EffectsTest, FiltersCutAndLiftWhereTheyShould) {
    std::vector<float> low = Sine(30.0, 1.0);
    tts::internal::ApplySteps({tts::internal::HighPass{200.0}}, kRate, &low);
    EXPECT_LT(Rms(low, 2400), 0.05);

    std::vector<float> bass = Sine(60.0, 1.0, 0.1);
    tts::internal::ApplySteps({tts::internal::LowShelf{150.0, 6.0, 0.707}}, kRate, &bass);
    EXPECT_NEAR(20.0 * std::log10(Rms(bass, 2400) / (0.1 / std::sqrt(2.0))), 6.0, 1.0);

    std::vector<float> top = Sine(8000.0, 1.0, 0.1);
    tts::internal::ApplySteps({tts::internal::HighShelf{2000.0, -6.0, 0.707}}, kRate, &top);
    EXPECT_NEAR(20.0 * std::log10(Rms(top, 2400) / (0.1 / std::sqrt(2.0))), -6.0, 1.0);

    std::vector<float> mud = Sine(350.0, 1.0, 0.1);
    tts::internal::ApplySteps({tts::internal::Peak{350.0, -4.0, 1.0}}, kRate, &mud);
    EXPECT_NEAR(20.0 * std::log10(Rms(mud, 2400) / (0.1 / std::sqrt(2.0))), -4.0, 0.5);
}

TEST(EffectsTest, TheCompressorTamesLoudPartsAndLeavesQuietOnes) {
    std::vector<float> loud = Sine(200.0, 1.0, 0.8);
    tts::internal::ApplySteps({tts::internal::Compress{-20.0, 4.0, 5.0, 100.0}}, kRate, &loud);
    EXPECT_LT(Rms(loud, 4800), 0.8 / std::sqrt(2.0) * 0.5);
    std::vector<float> quiet = Sine(200.0, 1.0, 0.01);
    const std::vector<float> before = quiet;
    tts::internal::ApplySteps({tts::internal::Compress{-20.0, 4.0, 5.0, 100.0}}, kRate, &quiet);
    EXPECT_EQ(quiet, before);
}

TEST(EffectsTest, TheRoomAddsATailAndTheLimiterHoldsTheCeiling) {
    std::vector<float> click(kRate, 0.0f);
    click[100] = 1.0f;
    tts::internal::ApplySteps({tts::internal::Room{0.5}}, kRate, &click);
    EXPECT_FLOAT_EQ(click[50], 0.0f);
    double tail = 0.0;
    for (std::size_t i = 100 + kRate / 100; i < 100 + kRate / 5; ++i) {
        tail += std::abs(click[i]);
    }
    EXPECT_GT(tail, 0.0);

    std::vector<float> hot = Sine(150.0, 1.0, 1.4);
    tts::internal::ApplySteps({tts::internal::Limit{0.9}}, kRate, &hot);
    float peak = 0.0f;
    for (float sample : hot) {
        peak = std::max(peak, std::abs(sample));
    }
    EXPECT_LE(peak, 0.9f + 1e-6f);
    EXPECT_GT(peak, 0.85f);
}

TEST(VoicesTest, TheInventoryNamesItsVoicesOnceAndHidesHowTheyAreMade) {
    const std::vector<tts::Voice>& voices = tts::Voices();
    ASSERT_EQ(voices.size(), 29u);
    EXPECT_EQ(voices.front().name, "narrator");
    std::set<std::string> names;
    for (const tts::Voice& voice : voices) {
        EXPECT_TRUE(names.insert(voice.name).second) << voice.name;
        EXPECT_EQ(voice.name.find('_'), std::string::npos) << voice.name;  // not an engine's file name
        EXPECT_TRUE(voice.gender == "female" || voice.gender == "male") << voice.name;
        EXPECT_TRUE(voice.accent == "american" || voice.accent == "british") << voice.name;
        EXPECT_FALSE(voice.revision.empty()) << voice.name;
        EXPECT_EQ(tts::FindVoice(voice.name), &voice);
    }
    EXPECT_EQ(tts::FindVoice("af_heart"), nullptr);
    EXPECT_EQ(tts::internal::LanguageOf(*tts::FindVoice("george")), "en-gb");
    EXPECT_EQ(tts::internal::LanguageOf(*tts::FindVoice("narrator")), "en-us");
    EXPECT_THROW(tts::internal::RecipeOf("nobody"), std::runtime_error);
    ASSERT_EQ(tts::Effects().size(), 1u);
    EXPECT_EQ(tts::Effects().front().name, "deep");
    EXPECT_THROW(tts::internal::RecipeOfEffect("shiny"), std::runtime_error);
}

}  // namespace
