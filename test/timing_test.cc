// Word times from the model's durations, chunking, and numbers in words: checked against values
// recorded from the Python stack (kokoro 0.9.4, num2words 0.5.6).
#include "g2p.h"
#include "numbers.h"
#include "utf.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using tts::internal::G2pToken;

struct Row {
    const char* text;
    const char32_t* phonemes;
    bool space;
    double start;
    double end;
};

// "The quick brown fox ..." as kokoro 0.9.4 spoke it with af_heart: the tokens, the durations
// the model predicted, and the times KPipeline.join_timestamps gave each token. In the second
// sentence four words stand in for the recorded ones, each with as many phonemes: the times come
// from the durations and the number of phonemes alone.
const Row kRows[] = {
        {"The", U"ðə", true, 0.25, 0.325},
        {"quick", U"kwˈɪk", true, 0.325, 0.5875},
        {"brown", U"bɹˈWn", true, 0.5875, 0.9875},
        {"fox", U"fˈɑks", true, 0.9875, 1.4375},
        {"jumps", U"ʤˈʌmps", true, 1.4375, 1.7625},
        {"over", U"ˈOvəɹ", true, 1.7625, 1.9625},
        {"the", U"ðə", true, 1.9625, 2.05},
        {"lazy", U"lˈAzi", true, 2.05, 2.425},
        {"dog", U"dˈɔɡ", false, 2.425, 3.15},
        {".", U".", true, 3.15, 3.325},
        {"Tobin", U"tˈɑbɪn", true, 3.325, 3.75},
        {"left", U"lˈɛft", true, 3.75, 4.0},
        {"this", U"ðɪs", true, 4.0, 4.2},
        {"ladder", U"lˈædəɹ", true, 4.2, 4.5375},
        {"at", U"æt", true, 4.5375, 4.6125},
        {"the", U"ði", true, 4.6125, 4.75},
        {"office", U"ˈɔfəs", false, 4.75, 5.45},
        {",", U",", true, 5.45, 5.55},
        {"and", U"ænd", true, 5.55, 5.675},
        {"nothing", U"nˈʌθɪŋ", true, 5.675, 6.0125},
        {"on", U"ˌɔn", true, 6.0125, 6.1125},
        {"this", U"ðɪs", true, 6.1125, 6.275},
        {"tray", U"tɹˈA", true, 6.275, 6.65},
        {"is", U"ɪz", true, 6.65, 6.7875},
        {"baked", U"bˈAkt", false, 6.7875, 7.5},
        {".", U".", false, 7.5, 7.65},
};
const std::vector<long> kDurations = {13, 1, 1, 2, 2, 1, 1, 2, 2, 3, 2, 2, 4, 3, 2, 3, 2, 4, 3, 3, 3, 3, 2, 2, 2, 2, 2, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 2, 2, 3, 3, 3, 2, 2, 2, 5, 4, 17, 5, 4, 1, 2, 3, 3, 3, 2, 2, 1, 2, 2, 2, 1, 2, 2, 2, 2, 2, 1, 2, 2, 3, 2, 2, 1, 1, 1, 1, 2, 2, 2, 3, 3, 4, 5, 12, 3, 2, 1, 1, 1, 2, 1, 2, 3, 3, 2, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 5, 2, 2, 2, 1, 3, 2, 6, 4, 3, 12, 6, 1};

std::vector<G2pToken> Tokens() {
    std::vector<G2pToken> tokens;
    for (const Row& row : kRows) {
        G2pToken token;
        token.text = row.text;
        token.phonemes = row.phonemes;
        token.has_phonemes = true;
        token.space_after = row.space;
        tokens.push_back(token);
    }
    return tokens;
}

TEST(TimingTest, WordTimesMatchKokorosForRecordedDurations) {
    const std::vector<G2pToken> tokens = Tokens();
    const auto times = tts::internal::JoinTimestamps(tokens, kDurations);
    ASSERT_EQ(times.size(), tokens.size());
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        EXPECT_NEAR(times[i].first, kRows[i].start, 1e-9) << tokens[i].text;
        EXPECT_NEAR(times[i].second, kRows[i].end, 1e-9) << tokens[i].text;
    }
}

TEST(TimingTest, TooFewDurationsGiveNoTimes) {
    const auto times = tts::internal::JoinTimestamps(Tokens(), {5, 3});
    for (const auto& time : times) {
        EXPECT_LT(time.first, 0.0);
    }
}

TEST(ChunkTest, AShortTextIsOneChunkWithItsPhonemesJoined) {
    const auto chunks = tts::internal::SplitChunks(Tokens());
    ASSERT_EQ(chunks.size(), 1u);
    EXPECT_EQ(tts::internal::ToUtf8(chunks[0].phonemes),
              "ðə kwˈɪk bɹˈWn fˈɑks ʤˈʌmps ˈOvəɹ ðə lˈAzi dˈɔɡ. tˈɑbɪn lˈɛft ðɪs lˈædəɹ æt ði ˈɔfəs, ænd nˈʌθɪŋ ˌɔn "
              "ðɪs tɹˈA ɪz bˈAkt.");
    EXPECT_EQ(chunks[0].tokens.size(), Tokens().size());
}

TEST(ChunkTest, ALongTextIsCutAtSentenceEndsUnderTheModelsLimit) {
    std::vector<G2pToken> tokens;
    for (int i = 0; i < 12; ++i) {
        for (const G2pToken& token : Tokens()) {
            tokens.push_back(token);
        }
        tokens.back().space_after = true;
    }
    const auto chunks = tts::internal::SplitChunks(tokens);
    ASSERT_GT(chunks.size(), 2u);
    std::size_t count = 0;
    for (const auto& chunk : chunks) {
        EXPECT_LE(chunk.phonemes.size(), 510u);
        EXPECT_FALSE(chunk.phonemes.empty());
        EXPECT_EQ(chunk.phonemes.back(), U'.');  // each cut is at a full stop
        count += chunk.tokens.size();
    }
    EXPECT_EQ(count, tokens.size());  // no token lost or repeated
}

TEST(NumbersTest, AsNum2wordsWritesThem) {
    using tts::internal::NumberWords;
    using tts::internal::Ordinal;
    using tts::internal::Year;
    EXPECT_EQ(NumberWords(0), "zero");
    EXPECT_EQ(NumberWords(21), "twenty-one");
    EXPECT_EQ(NumberWords(105), "one hundred and five");
    EXPECT_EQ(NumberWords(1234), "one thousand two hundred and thirty-four");
    EXPECT_EQ(NumberWords(1000000), "one million");
    EXPECT_EQ(Ordinal(1), "first");
    EXPECT_EQ(Ordinal(22), "twenty-second");
    EXPECT_EQ(Ordinal(100), "one hundredth");
    EXPECT_EQ(Ordinal(40), "fortieth");
    EXPECT_EQ(Year(1999), "nineteen hundred and ninety-nine");
    EXPECT_EQ(Year(1900), "nineteen hundred");
    EXPECT_EQ(Year(2018), "two thousand and eighteen");
    EXPECT_EQ(Year(2766), "twenty-seven hundred and sixty-six");
}

}  // namespace
