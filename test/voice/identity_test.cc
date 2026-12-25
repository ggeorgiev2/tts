#include "kokoro.h"
#include "test/voice/options.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace {

tts::Speech Say(const std::string& text, const tts::SpeakOptions& options) {
    static const std::unique_ptr<tts::Synthesizer> engine = tts::internal::MakeKokoro(ModelOptions());
    return engine->Speak(text, options);
}

// What a cache is keyed on: a revision for each thing the text uses, and none for plain text.
TEST(VoiceTest, TheIdentityNamesWhatTheTextUsesAndPlainTextIsUnchanged) {
    const auto identity = [](const std::string& text) { return Say(text, Voice("bella")).identity.voice; };
    EXPECT_EQ(identity("Gone."), "bella@1");
    EXPECT_EQ(identity("a < b [gone](/ɡˈɔn/)."), "bella@1");
    EXPECT_EQ(identity("<voice like=\"george\">Gone.</voice>"), "bella@1~george@1:0.35");  // one part: nothing joined
    EXPECT_EQ(identity("<level from=\"0.8\">Gone.</level>"), std::string("bella@1+marks@") + tts::kMarksRevision);
    EXPECT_EQ(identity("Gone <skip word=\"dah\" repetitions=\"2\">far away</skip>"),
              std::string("bella@1+marks@") + tts::kMarksRevision + "+skip@" + tts::kSkipRevision);
    EXPECT_EQ(identity("Gone. <voice like=\"george\"><level from=\"0.8\">Yes.</level></voice>"),
              std::string("bella@1 | bella@1~george@1:0.35+marks@") + tts::kMarksRevision + " | parts@" +
                  tts::kPartsRevision);
    // Speak trims the silence around what it says.
    const tts::Speech gone = Say("Gone.", Voice("bella"));
    EXPECT_LT(gone.words.front().start, 0.15);
    EXPECT_LT(gone.Seconds() - gone.words.back().end, 0.1);
}

}  // namespace
