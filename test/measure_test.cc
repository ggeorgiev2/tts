#include "tts/tts.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> MakeSine(double freq_hz, int sample_rate, double seconds, double amplitude = 0.5) {
    const std::size_t n = static_cast<std::size_t>(sample_rate * seconds);
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * kPi * freq_hz * static_cast<double>(i) / sample_rate));
    }
    return out;
}

TEST(MeasureTest, PureSinePitchHnrAndBrightness) {
    constexpr int kRate = 24000;
    const std::vector<float> sine = MakeSine(150.0, kRate, 1.0, 0.4);
    const tts::VoiceMetrics m = tts::MeasureAudio(sine, kRate);
    EXPECT_NEAR(m.pitch_hz, 150.0, 2.0);
    EXPECT_GT(m.hnr_db, 20.0);
    EXPECT_NEAR(m.brightness_hz, 150.0, 20.0);
    EXPECT_EQ(m.pace_wpm, 0.0);
}

TEST(MeasureTest, HarmonicWithNoiseHasLowerHnrAndHigherBrightness) {
    constexpr int kRate = 24000;
    const std::size_t n = kRate;
    std::vector<float> signal(n);
    std::uint32_t rng = 1234567u;
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double harmonic = 0.30 * std::sin(2.0 * kPi * 220.0 * t) +
                                0.15 * std::sin(2.0 * kPi * 440.0 * t) +
                                0.10 * std::sin(2.0 * kPi * 660.0 * t);
        rng = rng * 1664525u + 1013904223u;
        const double noise = (static_cast<double>(rng) / 4294967296.0 - 0.5) * 0.12;
        signal[i] = static_cast<float>(harmonic + noise);
    }
    const tts::VoiceMetrics m = tts::MeasureAudio(signal, kRate);
    EXPECT_NEAR(m.pitch_hz, 220.0, 4.0);
    EXPECT_GT(m.hnr_db, 3.0);
    EXPECT_LT(m.hnr_db, 25.0);
    EXPECT_GT(m.brightness_hz, 300.0);
}

TEST(MeasureTest, PaceWordsPerMinuteFromWordTimings) {
    constexpr int kRate = 24000;
    const std::vector<float> sine = MakeSine(180.0, kRate, 1.0, 0.2);
    std::vector<tts::Word> words;
    for (int i = 0; i < 10; ++i) {
        words.push_back(tts::Word{"word", 0.5 + i * 0.4, 0.5 + (i + 1) * 0.4});
    }
    // 10 words over 4.0 seconds = 150.0 WPM
    const tts::VoiceMetrics m = tts::MeasureAudio(sine, kRate, words);
    EXPECT_NEAR(m.pace_wpm, 150.0, 0.1);
}

}  // namespace
