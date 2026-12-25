#include "kokoro.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static const std::unique_ptr<tts::Synthesizer> engine = tts::internal::MakeKokoro(ModelOptions());
    return engine->Speak(text, options);
}

// Pinned (see README, "Pinned sounds"): a hesitant skip of yada three times in another person's
// voice: a pause, "uh" held to 0.55 s, a pause, then the whole run as the voice says it alone, its
// first yada at full stress, at the reading's loudness.
TEST(VoiceTest, PinnedHesitantSkipOfYadaInAnotherPersonsVoice) {
    if (!kPinnedPlatform) {
        GTEST_SKIP() << "pinned sounds are compared on macOS on Apple silicon only (README, \"Pinned sounds\")";
    }
    const std::string text =
        "What were you told to say when the ferry left? <voice like=\"george\" share=\"0.35\">\"Tell the keeper "
        "that the ferry has gone <skip type=\"hesitant\" word=\"yada\" repetitions=\"3\">past the lighthouse and "
        "out towards the open sea, and that</skip> it will not come back tonight.\"</voice>";
    const tts::Speech speech = Say(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "hesitant");
    EXPECT_EQ(skip.hesitation, "uh");
    EXPECT_NEAR(skip.seconds, 0.55, 0.01);  // the "uh" held
    const double level = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) /
                            RmsBetween(speech, std::max(0.0, skip.start - 2.0), skip.start));
    EXPECT_NEAR(level, 0.0, 4.0);
    EXPECT_EQ(speech.samples.size(), 180480u);
    EXPECT_EQ(Fingerprint(speech.samples), 1402091012145421747ull);
}

}  // namespace
