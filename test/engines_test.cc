#include "tts/tts.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

namespace {

TEST(EnginesTest, EnginesAreListedAndAnUnknownOneIsRefused) {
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
