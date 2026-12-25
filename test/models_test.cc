// The list of files `tts fetch` knows, and that it agrees with the pins in MODULE.bazel.
#include "tts/tts.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>

namespace {

TEST(ModelsTest, EveryFileIsPinnedTheSameWayInModuleBazel) {
    std::ifstream in("MODULE.bazel");
    ASSERT_TRUE(in);
    std::ostringstream text;
    text << in.rdbuf();
    const std::string module = text.str();
    int voices = 0;
    ASSERT_FALSE(tts::KnownFiles().empty());
    for (const tts::FileInfo& file : tts::KnownFiles()) {
        EXPECT_EQ(file.sha256.size(), 64u) << file.name;
        EXPECT_NE(module.find(file.sha256), std::string::npos) << file.name;
        EXPECT_FALSE(file.licence.empty());
        if (file.name.rfind("voice:", 0) == 0) {
            ++voices;
            const std::string name = file.name.substr(6);
            EXPECT_NE(module.find("\"" + name + "\": \"" + file.sha256 + "\""), std::string::npos) << name;
            // The URL names a revision, not a branch.
            EXPECT_NE(file.url.find("/resolve/dd4401a9add81ac692d20e240d22ec9dda82cc29/voices/" + name + ".bin"),
                      std::string::npos);
        } else {
            EXPECT_NE(module.find(file.url.substr(file.url.rfind('/') + 1)), std::string::npos) << file.url;
        }
    }
    EXPECT_EQ(voices, 28);
    EXPECT_NE(module.find("dd4401a9add81ac692d20e240d22ec9dda82cc29"), std::string::npos);
}

TEST(ModelsTest, EnginesAreListedAndAnUnknownOneIsRefused) {
    ASSERT_EQ(tts::Engines().size(), 1u);
    EXPECT_EQ(tts::Engines()[0], "kokoro");
    tts::SynthesizerOptions options;
    options.engine = "no-such-engine";
    try {
        tts::MakeSynthesizer(options);
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("kokoro"), std::string::npos) << e.what();
    }
}

}  // namespace
