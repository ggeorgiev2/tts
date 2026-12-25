// Canonical scan helpers and timed-cue restoration.
#include "tts/restore.h"
#include "tts/text.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

tts::TimedTextCues CuesFromWords(const std::string& spoken) {
    tts::TimedTextCues cues;
    std::size_t i = 0;
    int t = 0;
    while (i < spoken.size()) {
        while (i < spoken.size() && spoken[i] == ' ') {
            ++i;
        }
        const std::size_t b = i;
        while (i < spoken.size() && spoken[i] != ' ') {
            ++i;
        }
        if (b < i) {
            cues.push_back(tts::TimedTextCue{static_cast<double>(t), static_cast<double>(t + 1), spoken.substr(b, i - b)});
            ++t;
        }
    }
    return cues;
}

TEST(RestoreCanonicalTest, CurlyApostropheAndDashSpacing) {
    EXPECT_EQ(tts::NormalizeUtf8PunctuationForRestoreCompare("It\xe2\x80\x99s"), "It's");
    EXPECT_EQ(tts::NormalizeOutputForRestoreScan("hello world").normalized, "hello world");
    EXPECT_EQ(tts::NormalizeOutputForRestoreScan("It\xe2\x80\x99s").normalized, "It's");
    EXPECT_EQ(tts::NormalizeOutputForRestoreScan("a \xe2\x80\x94 b").normalized, std::string("a\xe2\x80\x94") + "b");
    EXPECT_EQ(tts::NormalizeOutputForRestoreScan("a \xe2\x80\x93 b").normalized, std::string("a\xe2\x80\x93") + "b");
    EXPECT_EQ(tts::NormalizeOutputForRestoreScan("x  \xe2\x80\x94  y").normalized, std::string("x\xe2\x80\x94") + "y");
    const auto mapped = tts::NormalizeOutputForRestoreScan("It\xe2\x80\x99s");
    EXPECT_EQ(mapped.old_byte_to_new_byte.size(), std::string("It\xe2\x80\x99s").size() + 1);
}

TEST(RestoreCuesTest, EmptyStepsLeaveCuesAlone) {
    tts::TimedTextCues cues = {{0, 1, "hello"}, {1, 2, "world"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{}, &cues);
    ASSERT_EQ(cues.size(), 2u);
    EXPECT_EQ(cues[0].text, "hello");
    EXPECT_EQ(cues[1].text, "world");
}

TEST(RestoreCuesTest, NoopEmDashAndHyphenJoins) {
    tts::TextStep step;
    step.input = std::string("a") + "\xe2\x80\x94" + "b";
    step.output = step.input;
    tts::TimedTextCues cues = {{0, 1, "a"}, {1, 2, "\xe2\x80\x94"}, {2, 3, "b"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{step}, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText(step.input));

    step.input = "COVID-19";
    step.output = step.input;
    cues = {{0, 1, "COVID-"}, {1, 2, "19"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{step}, &cues);
    EXPECT_EQ(tts::JoinTimedTextCues(cues), "COVID-19");
}

TEST(RestoreCuesTest, CurlyApostropheCueMatchesAsciiOutput) {
    tts::TextStep step;
    step.input = "It\xe2\x80\x99s fine";
    step.output = step.input;
    tts::TimedTextCues cues = {{0, 1, "It's"}, {1, 2, "fine"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{step}, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText(step.input));
}

TEST(RestoreCuesTest, YearAndTildeRoundTripThroughToSpeechText) {
    tts::SpeechTextOptions options;
    const tts::SpeechText made = tts::ToSpeechText("Trees lived ~20 years in 2016.", options);
    EXPECT_EQ(made.spoken, "Trees lived about twenty years in twenty sixteen.");
    tts::TimedTextCues cues = CuesFromWords(made.spoken);
    tts::RestoreTimedTextCues(made.steps, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)),
              tts::CanonicalRestoreText("Trees lived ~20 years in 2016."));
}

TEST(RestoreCuesTest, HourlyRateRestoresToOriginal) {
    const auto applied = tts::MakeHourlyRateFilter()->Apply("$0.01/hour");
    ASSERT_TRUE(applied);
    tts::TimedTextCues cues = CuesFromWords(applied->output);
    tts::RestoreTimedTextCues(std::vector<tts::TextFilterApplyResult>{*applied}, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText("$0.01/hour"));
}

TEST(RestoreCuesTest, MidCueHyphenatedNumberSplits) {
    tts::SpeechTextOptions options;
    const tts::SpeechText made = tts::ToSpeechText("that gentle 10-year-old horse", options);
    tts::TimedTextCues cues = CuesFromWords(made.spoken);
    tts::RestoreTimedTextCues(made.steps, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)),
              tts::CanonicalRestoreText("that gentle 10-year-old horse"));
}

TEST(RestoreCuesTest, SpuriousCommaDroppedAndMissingCommaAttached) {
    tts::TextStep step;
    step.input = "in 2015 and";
    step.output = "in twenty fifteen and";
    step.spans = {{3, 7, 3, 17}};
    tts::TimedTextCues cues = {{0, 1, "in"}, {1, 2, "twenty fifteen"}, {2, 3, ","}, {3, 4, "and"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{step}, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText("in 2015 and"));

    tts::TextStep comma;
    comma.input = "watering, until";
    comma.output = comma.input;
    cues = {{0, 1, "watering"}, {1, 2, "until"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{comma}, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText("watering, until"));
}

TEST(RestoreCuesTest, SemicolonClauseAndKorraSplit) {
    tts::TextStep semi;
    semi.input = "roses; it is";
    semi.output = semi.input;
    tts::TimedTextCues cues = {{0, 1, "roses."}, {1, 2, "It"}, {2, 3, "is"}};
    tts::RestoreTimedTextCues(std::vector<tts::TextStep>{semi}, &cues);
    EXPECT_EQ(cues[0].text, "roses;");
    EXPECT_EQ(cues[1].text, "it");

    tts::SpeechTextOptions options;
    options.default_pronunciation = true;
    const tts::SpeechText made = tts::ToSpeechText("Korra's path produced roses.", options);
    cues = {{0, 1, "Kor"}, {1, 2, "ra's"}, {2, 3, "path"}, {3, 4, "produce"}, {4, 5, "roses."}};
    tts::RestoreTimedTextCues(made.steps, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)),
              tts::CanonicalRestoreText("Korra's path produced roses."));
}

TEST(RestoreCuesTest, ForwardProjectionAppliesScaledSuffix) {
    tts::SpeechTextOptions options;
    const tts::SpeechText hook = tts::ToSpeechText("Martin claims $50k in garden repairs", options);
    const tts::SpeechText stt = tts::ToSpeechText("Martin claims $50,000 in garden repairs", options);
    EXPECT_EQ(hook.spoken, stt.spoken);
    tts::TimedTextCues cues = CuesFromWords("Martin claims $50,000 in garden repairs");
    tts::ApplyFilterStepsForwardToTimedTextCues(stt.steps, &cues);
    EXPECT_EQ(tts::CanonicalRestoreText(tts::JoinTimedTextCues(cues)), tts::CanonicalRestoreText(hook.spoken));
}

}  // namespace
