#include "marked_speech.h"
#include "speaker.h"
#include "test/voice/options.h"
#include "test/voice/sound.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

tts::internal::Speaker& Shared() {
    static tts::internal::Speaker speaker(ModelOptions());
    return speaker;
}

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    return tts::internal::SpeakMarked(Shared(), text, options);
}

TEST(VoiceTest, AHeldWordIsLengthenedInPlaceAndLaterWordsMoveWithIt) {
    const std::string plain = "Ask the gardener and remind him that path has reopened, uh dadada, she has finished.";
    const std::string held =
        "Ask the gardener and remind him that path has reopened, <level from=\"0.8\"><hold seconds=\"0.55\">uh</hold> "
        "dadada,</level> she has finished.";
    const tts::Speech whole = Say(plain, Voice("heart"));
    const tts::Speech speech = Say(held, Voice("heart"));
    ASSERT_EQ(speech.words.size(), whole.words.size());
    ASSERT_EQ(speech.holds.size(), 1u);
    const tts::Hold& hold = speech.holds[0];
    EXPECT_EQ(hold.text, "uh");
    EXPECT_EQ(speech.words[hold.word].text, "uh");
    EXPECT_LE(hold.factor, tts::kMaxHoldFactor + 1e-9);
    EXPECT_GT(hold.seconds, hold.own_seconds);
    const double added = speech.Seconds() - whole.Seconds();
    EXPECT_NEAR(added, hold.seconds - hold.own_seconds, 0.002);
    // Words before the hold keep their times; every word after it moves by what was added.
    for (std::size_t i = 0; i < speech.words.size(); ++i) {
        EXPECT_EQ(speech.words[i].text, whole.words[i].text);
        const double shift = i > hold.word ? added : 0.0;
        EXPECT_NEAR(speech.words[i].start, whole.words[i].start + shift, 0.002) << speech.words[i].text;
    }
    EXPECT_NEAR(speech.words[hold.word].end, whole.words[hold.word].end + added, 0.002);
    // The level span is quieter than the same words unmarked.
    const auto span = [](const tts::Speech& s, std::size_t first, std::size_t last) {
        const auto a = static_cast<long>(s.words[first].start * s.sample_rate);
        const auto b = static_cast<long>(s.words[last].end * s.sample_rate);
        return Rms(std::vector<float>(s.samples.begin() + a, s.samples.begin() + b));
    };
    const std::size_t filler = hold.word + 1;
    EXPECT_NEAR(span(speech, filler, filler) / span(whole, filler, filler), 0.8, 0.03);
    EXPECT_THROW(Say("<hold seconds=\"0.5\">uh dadada</hold>", Voice("heart")), std::runtime_error);
    EXPECT_THROW(Say("<hold seconds=\"lots\">uh</hold>", Voice("heart")), std::runtime_error);
}

}  // namespace
