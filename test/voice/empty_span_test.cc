#include "joined_speech.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

TEST(VoiceTest, AVoiceSpanAroundNothingIsSaidAsAnEmptyText) {
    for (const char* text : {"<voice like=\"george\"></voice>", "<voice like=\"george\">   </voice>"}) {
        std::vector<std::string> said;
        const tts::Speech speech = tts::internal::SpeakJoined(
            text, tts::SpeakOptions{}, [&](std::string_view part, const tts::SpeakOptions&, double*) {
                said.emplace_back(part);
                return tts::Speech{};
            });
        EXPECT_EQ(said, std::vector<std::string>{""}) << text;
        EXPECT_TRUE(speech.samples.empty()) << text;
    }
}

}  // namespace
