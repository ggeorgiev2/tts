#include "tts/tts.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> MakeTone(double freq_hz, int sample_rate, double seconds, double amp) {
    const std::size_t n = static_cast<std::size_t>(sample_rate * seconds);
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = static_cast<float>(amp * std::sin(2.0 * kPi * freq_hz * static_cast<double>(i) / sample_rate));
    }
    return out;
}

TEST(MasterTest, IntegratedLoudnessMatchesSineReference) {
    constexpr int kRate = 24000;
    // Silence returns -70 LUFS.
    EXPECT_LE(tts::IntegratedLoudnessLufs(std::vector<float>(kRate, 0.0f), kRate), -69.9);
    // 1 kHz sine at -18 dBFS peak has RMS -21 dBFS; with BS.1770 K-weighting (~+0.7 dB at 1 kHz),
    // loudness should be close to -21 LUFS.
    const double amp = std::pow(10.0, -18.0 / 20.0);
    const std::vector<float> tone = MakeTone(1000.0, kRate, 1.5, amp);
    const double lufs = tts::IntegratedLoudnessLufs(tone, kRate);
    EXPECT_NEAR(lufs, -21.0, 1.5);
}

TEST(MasterTest, TruePeakDetectsIntersamplePeaks) {
    // 0.707 alternating (+, +, -, -) at fs/4 has sample peak 0.707 (-3 dBFS),
    // but continuous reconstructed peak is 1.0 (0 dBTP).
    std::vector<float> x(256, 0.0f);
    for (std::size_t i = 0; i < x.size(); ++i) {
        x[i] = ((i % 4) < 2) ? 0.70710678f : -0.70710678f;
    }
    const double tp = tts::TruePeakDb(x);
    EXPECT_GT(tp, -1.0);
}

TEST(MasterTest, EncodeAndDecodeMp3RoundTrip) {
    constexpr int kRate = 24000;
    const std::vector<float> tone = MakeTone(440.0, kRate, 1.0, 0.3);
    const std::vector<std::uint8_t> mp3 = tts::EncodeMp3(tone, kRate, 64, 2);
    ASSERT_GT(mp3.size(), 1000u);

    int decoded_rate = 0;
    const std::vector<float> decoded = tts::DecodeMp3(mp3.data(), mp3.size(), &decoded_rate);
    EXPECT_EQ(decoded_rate, kRate);
    EXPECT_GT(decoded.size(), static_cast<std::size_t>(0.9 * kRate));
    EXPECT_LT(decoded.size(), static_cast<std::size_t>(1.2 * kRate));
    EXPECT_GT(tts::TruePeakDb(decoded), -15.0);
}

TEST(MasterTest, MasterClipTightensPausesTrimsEdgesAndHitsLoudnessAndPeak) {
    constexpr int kRate = 24000;
    // Construct: 0.6s silence + 0.5s tone ("hello") + 1.2s silence + 0.5s tone ("world") + 0.6s silence
    tts::Speech speech;
    speech.sample_rate = kRate;
    speech.identity.engine = "kokoro";
    speech.identity.voice = "george@1";

    const auto append_silence = [&](double sec) {
        speech.samples.insert(speech.samples.end(), static_cast<std::size_t>(sec * kRate), 0.0f);
    };
    const auto append_speech_like = [&](double sec) {
        const std::size_t n = static_cast<std::size_t>(sec * kRate);
        for (std::size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / kRate;
            const double s = 0.05 * std::sin(2.0 * kPi * 160.0 * t) +
                             0.03 * std::sin(2.0 * kPi * 480.0 * t) +
                             0.02 * std::sin(2.0 * kPi * 960.0 * t);
            speech.samples.push_back(static_cast<float>(s));
        }
    };

    append_silence(0.6);
    speech.words.push_back(tts::Word{"hello", 0.6, 1.1});
    append_speech_like(0.5);
    append_silence(1.2);
    speech.words.push_back(tts::Word{"world", 2.3, 2.8});
    append_speech_like(0.5);
    append_silence(0.6);

    const tts::MasteredClip clip = tts::MasterClip(speech);
    ASSERT_FALSE(clip.mp3.empty());
    ASSERT_FALSE(clip.decoded_samples.empty());
    EXPECT_EQ(clip.sample_rate, kRate);
    EXPECT_EQ(clip.identity.voice, "george@1");
    EXPECT_NE(clip.vtt.find("WEBVTT"), std::string::npos);

    // Total raw was 3.4s.
    // Edge trim removes ~0.45s from each side (~0.9s total), pause tighten removes ~0.75s from 1.2s -> 0.45s.
    // Expected mastered duration ~1.75s (allow small MP3 frame padding).
    EXPECT_LT(clip.seconds, 2.1);
    EXPECT_GT(clip.seconds, 1.5);

    // Word timings adjusted: "hello" near 0.15s, "world" near 0.15 + 0.5 + 0.45 = 1.10s.
    ASSERT_EQ(clip.words.size(), 2u);
    EXPECT_NEAR(clip.words[0].start, 0.15, 0.05);
    EXPECT_NEAR(clip.words[1].start, 1.10, 0.08);

    // Loudness near -18 LUFS and decoded true peak <= -1.5 dBTP.
    EXPECT_NEAR(clip.lufs, -18.0, 1.5);
    EXPECT_LE(clip.true_peak_db, -1.5);
}

}  // namespace
