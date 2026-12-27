#include "kokoro.h"
#include "test/voice/options.h"
#include "tts/tts.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

tts::Speech Say(const std::string& text, const std::string& voice) {
    static const std::unique_ptr<tts::Synthesizer> engine = tts::internal::MakeKokoro(ModelOptions());
    return engine->Speak(text, Voice(voice));
}

TEST(BritishMaleVoicesTest, PredefinedVoicesMasterCleanlyAndAreAcousticallyDistinct) {
    const std::string text =
        "The watch officer looked across the dark water toward the distant lights on the horizon.";

    const std::vector<std::string> voices = {
        "george",
        "fable",
        "daniel",
        "gb-male-older-deep",
        "gb-male-young-officer",
        "gb-male-young-articulate",
        "gb-male-young-quick",
        "gb-male-youngest",
    };

    std::map<std::string, tts::VoiceMetrics> metrics;
    for (const std::string& name : voices) {
        const tts::Speech speech = Say(text, name);
        ASSERT_FALSE(speech.samples.empty()) << name;
        ASSERT_FALSE(speech.words.empty()) << name;
        EXPECT_EQ(speech.identity.voice, name + "@1");

        const tts::VoiceMetrics m = tts::MeasureSpeech(speech);
        EXPECT_GT(m.pitch_hz, 75.0) << name;
        EXPECT_LT(m.pitch_hz, 350.0) << name;
        EXPECT_GT(m.brightness_hz, 300.0) << name;
        EXPECT_GT(m.pace_wpm, 80.0) << name;
        metrics[name] = m;

        const tts::MasteredClip clip = tts::MasterClip(speech);
        ASSERT_FALSE(clip.mp3.empty()) << name;
        ASSERT_FALSE(clip.decoded_samples.empty()) << name;
        EXPECT_LE(clip.true_peak_db, -1.5) << name;
        EXPECT_NEAR(clip.lufs, -18.0, 2.0) << name;
    }

    // Distinctness relative to base voices:
    // older-deep is lower in pitch than plain george
    EXPECT_LT(metrics["gb-male-older-deep"].pitch_hz, metrics["george"].pitch_hz - 4.0);
    // young-articulate is higher in pitch than plain george
    EXPECT_GT(metrics["gb-male-young-articulate"].pitch_hz, metrics["george"].pitch_hz + 4.0);
    // young-officer is higher in pitch than plain fable
    EXPECT_GT(metrics["gb-male-young-officer"].pitch_hz, metrics["fable"].pitch_hz + 4.0);
    // young-quick is higher in pitch than plain daniel and faster than young-officer
    EXPECT_GT(metrics["gb-male-young-quick"].pitch_hz, metrics["daniel"].pitch_hz + 4.0);
    EXPECT_GT(metrics["gb-male-young-quick"].pace_wpm, metrics["gb-male-young-officer"].pace_wpm + 10.0);
    // youngest is higher in pitch than plain george and older-deep
    EXPECT_GT(metrics["gb-male-youngest"].pitch_hz, metrics["george"].pitch_hz + 4.0);
    EXPECT_GT(metrics["gb-male-youngest"].pitch_hz, metrics["gb-male-older-deep"].pitch_hz + 15.0);
}

}  // namespace
