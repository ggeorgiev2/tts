#include "tts/tts.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

TEST(VoicesTest, PredefinedBritishMaleVoicesExistWithRevisions) {
    const std::vector<std::string> expected = {
        "gb-male-older-deep",
        "gb-male-young-officer",
        "gb-male-young-articulate",
        "gb-male-young-quick",
        "gb-male-youngest",
    };
    for (const std::string& name : expected) {
        const tts::Voice* voice = tts::FindVoice(name);
        ASSERT_NE(voice, nullptr) << "missing voice: " << name;
        EXPECT_EQ(voice->name, name);
        EXPECT_EQ(voice->gender, "male");
        EXPECT_EQ(voice->accent, "british");
        EXPECT_FALSE(voice->description.empty());
        EXPECT_FALSE(voice->revision.empty());
    }
}

TEST(VoicesTest, ExistingVoicesPreserved) {
    for (const char* name : {"narrator", "emma", "bella", "fable", "puck", "heart",
                             "michael", "isabella", "george", "lewis", "daniel"}) {
        EXPECT_NE(tts::FindVoice(name), nullptr) << "missing voice: " << name;
    }
    EXPECT_GE(tts::Voices().size(), 34u);
}

TEST(VoicesTest, RevisionsAreNamedAndCarriedByEveryVoice) {
    EXPECT_EQ(std::string(tts::kModelRevision), "kokoro-v1.0");
    EXPECT_EQ(std::string(tts::kG2pRevision), "1");
    EXPECT_EQ(std::string(tts::kMasterRevision), "1");
    for (const tts::Voice& voice : tts::Voices()) {
        EXPECT_FALSE(voice.revision.empty()) << voice.name;
        EXPECT_EQ(voice.synthesizer.model, tts::kModelRevision) << voice.name;
        EXPECT_EQ(voice.synthesizer.g2p, tts::kG2pRevision) << voice.name;
        EXPECT_EQ(voice.synthesizer.master, tts::kMasterRevision) << voice.name;
    }
}

}  // namespace
