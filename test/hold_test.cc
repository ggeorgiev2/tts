// A held word and a quieter span, on a made sound (no model): the hold's length, its cap, that the
// voice's pitch stays, that it joins without a click, and how mark tags are read.
#include "internal.h"
#include "mark_tags.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {

constexpr int kRate = 24000;

// 0.2 s of silence, a 0.15 s voiced "word" at 150 Hz with a soft onset and end, 0.2 s of silence.
std::vector<float> Word() {
    std::vector<float> x(static_cast<std::size_t>(0.55 * kRate), 0.0f);
    const int a = static_cast<int>(0.2 * kRate);
    const int n = static_cast<int>(0.15 * kRate);
    for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double env = std::sin(std::numbers::pi * i / n);
        double v = 0.0;
        for (int h = 1; h <= 5; ++h) {
            v += std::sin(2 * std::numbers::pi * 150.0 * h * t) / h;
        }
        x[static_cast<std::size_t>(a + i)] = static_cast<float>(0.3 * env * v);
    }
    return x;
}

// The period, in samples, of the strongest self-likeness of 40 ms at `at`.
int Period(const std::vector<float>& x, std::size_t at) {
    double best = -1.0;
    int lag_at = 0;
    for (int lag = kRate / 380; lag < kRate / 65; ++lag) {
        double c = 0.0;
        for (std::size_t k = at; k < at + 960; ++k) {
            c += x[k] * x[k + static_cast<std::size_t>(lag)];
        }
        if (c > best) {
            best = c;
            lag_at = lag;
        }
    }
    return lag_at;
}

TEST(HoldTest, TheWordsSoundingPartIsFoundFromItsOwnPeak) {
    const std::vector<float> x = Word();
    const auto [a, b] = tts::internal::SoundingSpan(x, kRate, 0.17, 0.38);
    EXPECT_NEAR(static_cast<double>(a) / kRate, 0.2, 0.02);
    EXPECT_NEAR(static_cast<double>(b) / kRate, 0.35, 0.02);
}

TEST(HoldTest, AHoldLengthensTheSoundInPlaceAtTheVoicesOwnPitch) {
    std::vector<float> x = Word();
    const std::size_t before = x.size();
    const tts::internal::HeldSound held = tts::internal::HoldSound(&x, kRate, 0.2, 0.35, 0.4, 7);
    EXPECT_FALSE(held.clamped);
    EXPECT_NEAR(held.seconds, 0.4, 0.01);
    EXPECT_NEAR(static_cast<double>(x.size() - before) / kRate, held.added_seconds, 1e-9);
    EXPECT_GT(held.factor, 2.0);
    EXPECT_LE(held.factor, tts::kMaxHoldFactor);
    // In the middle of the held sound the voice is still at about 150 Hz (160 samples).
    EXPECT_NEAR(Period(x, static_cast<std::size_t>(0.38 * kRate)), 160, 6);
    // No click: no step between neighbouring samples larger than the sound's own steepest.
    float steepest = 0.0f;
    for (std::size_t i = 1; i < x.size(); ++i) {
        steepest = std::max(steepest, std::fabs(x[i] - x[i - 1]));
    }
    EXPECT_LT(steepest, 0.25f);
}

TEST(HoldTest, AHoldNeverGoesPastFiveTimesAndSaysSo) {
    std::vector<float> x = Word();
    const tts::internal::HeldSound held = tts::internal::HoldSound(&x, kRate, 0.2, 0.35, 3.0, 7);
    EXPECT_TRUE(held.clamped);
    EXPECT_NEAR(held.factor, tts::kMaxHoldFactor, 0.15);
    EXPECT_LT(held.seconds, 0.75);
}

TEST(HoldTest, AHoldShorterThanTheWordLeavesItAsItIs) {
    std::vector<float> x = Word();
    const std::vector<float> was = x;
    const tts::internal::HeldSound held = tts::internal::HoldSound(&x, kRate, 0.2, 0.35, 0.05, 7);
    EXPECT_EQ(x, was);
    EXPECT_EQ(held.factor, 1.0);
}

TEST(HoldTest, AWordAlreadyLongEnoughNeedsNoVoicePeriods) {
    std::vector<float> x(static_cast<std::size_t>(0.2 * kRate), 0.0f);  // 25 ms of sound: too few to hold
    for (std::size_t i = 2400; i < 3000; ++i) {
        x[i] = 0.3f * static_cast<float>(std::sin(2 * std::numbers::pi * 100.0 * static_cast<double>(i) / kRate));
    }
    const std::vector<float> was = x;
    EXPECT_EQ(tts::internal::HoldSound(&x, kRate, 0.1, 0.125, 0.01, 7).factor, 1.0);
    EXPECT_EQ(x, was);
    EXPECT_THROW(tts::internal::HoldSound(&x, kRate, 0.1, 0.125, 0.5, 7), std::runtime_error);
}

TEST(HoldTest, AWordAtTheVeryStartOfTheClipIsHeld) {
    // 80 ms at 80 Hz from the first sample: the held part's first peak is under a period in.
    std::vector<float> x(static_cast<std::size_t>(0.3 * kRate), 0.0f);
    for (std::size_t i = 0; i < static_cast<std::size_t>(0.08 * kRate); ++i) {
        x[i] = 0.3f * static_cast<float>(std::cos(2 * std::numbers::pi * 80.0 * (static_cast<double>(i) - 250.0) / kRate));
    }
    const std::size_t before = x.size();
    const tts::internal::HeldSound held = tts::internal::HoldSound(&x, kRate, 0.0, 0.08, 0.12, 7);
    EXPECT_GT(held.seconds, 0.1);
    EXPECT_GT(x.size(), before);
}

TEST(HoldTest, TheSameHoldGivesTheSameSamples) {
    std::vector<float> x = Word();
    std::vector<float> y = Word();
    tts::internal::HoldSound(&x, kRate, 0.2, 0.35, 0.5, 3);
    tts::internal::HoldSound(&y, kRate, 0.2, 0.35, 0.5, 3);
    EXPECT_EQ(x, y);
}

TEST(HoldTest, ALevelScalesItsSpanEasedInAndOut) {
    std::vector<float> x(kRate, 0.5f);
    tts::internal::ChangeLevel(&x, kRate, 0.4, 0.6, 0.8, 0.5);
    EXPECT_FLOAT_EQ(x[static_cast<std::size_t>(0.2 * kRate)], 0.5f);
    EXPECT_NEAR(x[static_cast<std::size_t>(0.4 * kRate)], 0.4, 1e-3);
    EXPECT_NEAR(x[static_cast<std::size_t>(0.6 * kRate)], 0.25, 1e-3);
    EXPECT_NEAR(x[static_cast<std::size_t>(0.63 * kRate)], 0.375, 0.01);  // half way back
    EXPECT_FLOAT_EQ(x[static_cast<std::size_t>(0.8 * kRate)], 0.5f);
}

TEST(MarkTagsTest, MarksComeOutOfTheTextWithTheirSpans) {
    std::vector<tts::internal::Mark> marks;
    const std::string plain = tts::internal::WithoutMarkTags(
        "gone, <level from=\"0.8\" to=\"0.5\"><hold seconds=\"0.55\">uh</hold> dadada,</level> and", &marks);
    EXPECT_EQ(plain, "gone, uh dadada, and");
    ASSERT_EQ(marks.size(), 2u);
    EXPECT_EQ(marks[0].kind, "level");
    EXPECT_EQ(plain.substr(marks[0].begin, marks[0].end - marks[0].begin), "uh dadada,");
    EXPECT_EQ(marks[0].attributes.at("to"), "0.5");
    EXPECT_EQ(marks[1].kind, "hold");
    EXPECT_EQ(plain.substr(marks[1].begin, marks[1].end - marks[1].begin), "uh");
    EXPECT_EQ(marks[1].attributes.at("seconds"), "0.55");
    // A `<` that opens no mark is text, and so is a voice tag.
    EXPECT_EQ(tts::internal::WithoutMarkTags("a < b <holder> <voice like=\"x\">c</voice>"),
              "a < b <holder> <voice like=\"x\">c</voice>");
}

TEST(MarkTagsTest, MistakesAreRefused) {
    EXPECT_THROW(tts::internal::FindMarkTags("<hold seconds=\"1\">uh"), std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("uh</hold>"), std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<hold for=\"1\">uh</hold>"), std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<hold seconds=1>uh</hold>"), std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<hold seconds=\"1\"><hold seconds=\"1\">uh</hold></hold>"),
                 std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<hold seconds=\"1\"><level from=\"1\">uh</level></hold>"),
                 std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<level from=\"1\"><hold seconds=\"1\">uh</level></hold>"),
                 std::runtime_error);
}

}  // namespace
