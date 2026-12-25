// The rules of a <skip> (no model): its place, its type, the draws, the fillers, and the marks it
// becomes. What it sounds like is in test/voice.
#include "hold.h"
#include "mark_tags.h"
#include "skip_tags.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <vector>

namespace {

using tts::internal::ExpandSkips;
using tts::internal::PlaceSkips;
using tts::internal::SkipPlan;

const std::string kInTheMiddle =
    "Ask the gardener and remind him that that path has reopened <skip word=\"dah\">in the North-East; that we "
    "are walking East-North-East, and that</skip> she has planted altogether seven roses.";

std::vector<SkipPlan> Plans(const std::string& text, const std::string& voice = "bella") {
    std::vector<SkipPlan> plans;
    ExpandSkips(PlaceSkips(text), voice, &plans, [](const std::string&) { return 0.17; });
    return plans;
}

TEST(SkipTest, ASkipKnowsItsPlaceAndItsTypeFollowsIt) {
    const std::vector<SkipPlan> middle = Plans(kInTheMiddle);
    ASSERT_EQ(middle.size(), 1u);
    EXPECT_EQ(middle[0].place, "middle");
    EXPECT_EQ(middle[0].type, "hesitant");
    EXPECT_EQ(middle[0].text, "in the North-East; that we are walking East-North-East, and that");
    const std::vector<SkipPlan> ends =
        Plans("<skip word=\"tah\">Seen from the window.</skip> She waited; <skip word=\"tah\">we waved.</skip>");
    ASSERT_EQ(ends.size(), 2u);
    EXPECT_EQ(ends[0].place, "start");
    EXPECT_EQ(ends[1].place, "end");
    EXPECT_EQ(ends[0].type, "plain");
    EXPECT_EQ(ends[1].type, "plain");
    EXPECT_TRUE(ends[0].hesitation.empty());
    // The text says otherwise.
    EXPECT_EQ(Plans("Gone <skip word=\"dah\" type=\"plain\">far away</skip> now.")[0].type, "plain");
    EXPECT_EQ(Plans("Gone <skip word=\"dah\" type=\"hesitant\">far away.</skip>")[0].hesitation.empty(), false);
    // The end of a voice span with more text after it is the middle of the text.
    EXPECT_NE(PlaceSkips("<voice like=\"george\">Gone <skip word=\"dah\">far.</skip></voice> Yes.").find(
                  "place=\"middle\""),
              std::string::npos);
}

TEST(SkipTest, TheHesitationIsAnUhThenAPause) {
    for (int i = 0; i < 200; ++i) {
        const SkipPlan plan = Plans(kInTheMiddle + " " + std::to_string(i))[0];
        EXPECT_EQ(plan.hesitation, "uh");  // never "er", "ah" or anything else
        EXPECT_EQ(plan.hesitation_phonemes, "ˈʌː");
        EXPECT_DOUBLE_EQ(plan.hesitation_seconds, 0.55);
        EXPECT_DOUBLE_EQ(plan.pause_seconds, 0.2);
        EXPECT_DOUBLE_EQ(plan.pause_before_seconds, 0.2);
    }
}

TEST(SkipTest, TheSameInputDrawsTheSame) {
    std::vector<SkipPlan> a;
    std::vector<SkipPlan> b;
    const std::string text = PlaceSkips(kInTheMiddle);
    const auto rep = [](const std::string&) { return 0.17; };
    EXPECT_EQ(ExpandSkips(text, "bella", &a, rep), ExpandSkips(text, "bella", &b, rep));
    EXPECT_EQ(a[0].hesitation_seconds, b[0].hesitation_seconds);
}

TEST(SkipTest, EachFillerIsItsOwnRun) {
    EXPECT_EQ(tts::internal::FillerRun("dah", 3).first, "dˌʌdˌʌdˈʌ");
    EXPECT_EQ(tts::internal::FillerRun("tah", 3).first, "tˌʌtˌʌtˈɑ");
    EXPECT_EQ(tts::internal::FillerRun("blah", 3).first, "blˈʌblʌblʌ");
    // yada: the first and the last at full stress, any between weaker; one alone at full stress.
    EXPECT_EQ(tts::internal::FillerRun("yada", 3).first, "jˈædəjˌædəjˈædə");
    EXPECT_EQ(tts::internal::FillerRun("yada", 4).first, "jˈædəjˌædəjˌædəjˈædə");
    EXPECT_EQ(tts::internal::FillerRun("yada", 2).first, "jˈædəjˈædə");
    EXPECT_EQ(tts::internal::FillerRun("yada", 1).first, "jˈædə");
    EXPECT_EQ(tts::internal::FillerRun("dah", 5).first, "dˌʌdˌʌdˌʌdˌʌdˈʌ");
    EXPECT_EQ(tts::internal::FillerRun("dah", 3).second, "dadada");
    EXPECT_THROW(tts::internal::FillerRun("la", 3), std::runtime_error);
    // A hesitant skip is at the reading's level, blah fading from it; a plain one at four fifths.
    const SkipPlan blah = Plans("Gone <skip word=\"blah\">far away</skip> now.")[0];
    EXPECT_EQ(blah.type, "hesitant");
    EXPECT_DOUBLE_EQ(blah.level_from, 1.0);
    EXPECT_DOUBLE_EQ(blah.level_to, 0.625);
    EXPECT_DOUBLE_EQ(Plans(kInTheMiddle)[0].level_to, 1.0);
    const SkipPlan plain = Plans("Gone <skip type=\"plain\" word=\"blah\">far away</skip> now.")[0];
    EXPECT_DOUBLE_EQ(plain.level_from, 0.8);
    EXPECT_DOUBLE_EQ(plain.level_to, 0.5);
    // auto is three; N is N.
    EXPECT_TRUE(Plans("Gone <skip word=\"dah\" repetitions=\"auto\">far away</skip> now.")[0].repetitions_auto);
    EXPECT_EQ(Plans("Gone <skip word=\"dah\" repetitions=\"4\">far away</skip> now.")[0].filler_phonemes,
              "dˌʌdˌʌdˌʌdˈʌ");
}

TEST(SkipTest, ASkipBecomesALevelAroundItsHeldHesitationAndFiller) {
    std::vector<SkipPlan> plans;
    const std::string out = ExpandSkips(PlaceSkips(kInTheMiddle), "bella", &plans, [](const std::string&) { return 0.17; });
    EXPECT_EQ(out.find("North-East"), std::string::npos);
    EXPECT_NE(out.find("reopened <level from=\"1.000\" to=\"1.000\" skip=\"0\"><hold seconds=\""),
              std::string::npos);
    EXPECT_NE(out.find("most=\"4.000\""), std::string::npos);
    // Auto: 1.6 s for 10 words, less 0.95 s of pause, "uh" and pause, over 0.17 s: four.
    EXPECT_NE(out.find("](/dˌʌdˌʌdˌʌdˈʌ/),</level> she has"), std::string::npos);
    // At the end the filler closes the sentence; a plain skip has no hold.
    std::vector<SkipPlan> end;
    const std::string closing = ExpandSkips(PlaceSkips("She waited; <skip word=\"dah\" repetitions=\"3\">we waved.</skip>"), "bella", &end);
    EXPECT_NE(closing.find("[dadada](/dˌʌdˌʌdˈʌ/).</level>"), std::string::npos);
    EXPECT_EQ(closing.find("<hold"), std::string::npos);
    // The marks it becomes are ones the engine reads.
    EXPECT_NO_THROW(tts::internal::FindMarkTags(out));
}

TEST(SkipTest, MistakesAreRefused) {
    EXPECT_THROW(Plans("Gone <skip>far</skip> now."), std::runtime_error);                     // no word
    EXPECT_THROW(Plans("Gone <skip word=\"dah\" type=\"sometimes\">far</skip> now."), std::runtime_error);
    EXPECT_THROW(Plans("Gone <skip word=\"dah\" repetitions=\"0\">far</skip> now."), std::runtime_error);
    EXPECT_THROW(Plans("Gone <skip word=\"dah\" repetitions=\"many\">far</skip> now."), std::runtime_error);
    EXPECT_THROW(Plans("Gone <skip word=\"dah\" colour=\"red\">far</skip> now."), std::runtime_error);
    EXPECT_THROW(Plans("Gone <skip word=\"dah\"> ; </skip> now."), std::runtime_error);         // no word in it
    EXPECT_THROW(tts::internal::FindMarkTags("<level from=\"0.8\"><skip word=\"dah\">far</skip></level>"),
                 std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<skip word=\"dah\"><hold seconds=\"1\">far</hold></skip>"),
                 std::runtime_error);
    EXPECT_THROW(tts::internal::FindMarkTags("<skip word=\"dah\">far"), std::runtime_error);
    // The check does not hear a skip's words: they are not said.
    EXPECT_EQ(tts::internal::WithoutMarkTags("Gone <skip word=\"dah\">far away</skip> now."), "Gone  now.");
}

TEST(SkipTest, AutoRepetitionsFollowTheSkippedWordsAndTheVoice) {
    // 10 words: a skip of 1.6 s; less a 0.35 s "uh", 1.25 s of filler; at 0.25 s a repetition, five.
    const tts::internal::AutoRepetitions ten = tts::internal::AutoRepetitionsFor(10, 0.35, 0.25);
    EXPECT_DOUBLE_EQ(ten.target_seconds, 1.6);
    EXPECT_DOUBLE_EQ(ten.exact, 5.0);
    EXPECT_EQ(ten.count, 5);
    // Three words, plain, a slow voice: 1.075 s over 0.36 s is three.
    EXPECT_EQ(tts::internal::AutoRepetitionsFor(3, 0.0, 0.36).count, 3);
    // Never fewer than three or more than five, as the recordings ran.
    EXPECT_EQ(tts::internal::AutoRepetitionsFor(1, 0.7, 0.4).count, 3);
    EXPECT_EQ(tts::internal::AutoRepetitionsFor(60, 0.0, 0.17).count, 5);
    EXPECT_EQ(tts::internal::CountWords("in the North-East; that we are walking East-North-East, and that"), 10u);
}

TEST(SkipTest, AutoForAPlainSkipFollowsItsLength) {
    // Not five for every plain skip: two for a word or two, growing to five by eight words.
    EXPECT_EQ(tts::internal::PlainAutoRepetitionsFor(1).count, 2);
    EXPECT_EQ(tts::internal::PlainAutoRepetitionsFor(3).count, 3);
    EXPECT_EQ(tts::internal::PlainAutoRepetitionsFor(5).count, 4);
    EXPECT_EQ(tts::internal::PlainAutoRepetitionsFor(8).count, 5);
    EXPECT_EQ(tts::internal::PlainAutoRepetitionsFor(40).count, 5);
    const auto plan = [](const std::string& text) {
        std::vector<tts::internal::SkipPlan> plans;
        tts::internal::ExpandSkips(tts::internal::PlaceSkips(text), "bella", &plans,
                                   [](const std::string&) { return 0.17; });
        return plans.at(0);
    };
    EXPECT_EQ(plan("Gone, <skip type=\"plain\" word=\"dah\">far</skip> now.").repetitions, 2);
    // Eight words at the end of a sentence: five.
    EXPECT_EQ(plan("of this other garden; <skip type=\"plain\" word=\"dah\">that this garden was reopening in "
                   "the N.E.</skip>").repetitions, 5);
}

TEST(SkipTest, PunctuationAndSignsAreNotWords) {
    for (const char* sign : {"\u201c", "\u201d", "\u2018", "\u2014", "\u2026", "\u20ac", "\u00a3", "\u00ab"}) {
        EXPECT_FALSE(tts::internal::IsWordText(sign)) << sign;
    }
    for (const char* word : {"no", "5", "caf\u00e9", "\u00c9mile", "\u201cno\u201d"}) {
        EXPECT_TRUE(tts::internal::IsWordText(word)) << word;
    }
    EXPECT_EQ(tts::internal::CountWords("and \u201c more \u201d \u2014 besides"), 3u);
    EXPECT_EQ(tts::internal::FillerSyllables("yada"), 2);
    EXPECT_EQ(tts::internal::FillerSyllables("dah"), 1);
}

// A held sound on a made voiced word: the skip's cap of four is kept however long it is asked for.
TEST(SkipTest, AHesitationIsNeverHeldPastFourTimes) {
    constexpr int kRate = 24000;
    std::vector<float> x(static_cast<std::size_t>(0.55 * kRate), 0.0f);
    const int a = static_cast<int>(0.2 * kRate);
    const int n = static_cast<int>(0.15 * kRate);
    for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate;
        double v = 0.0;
        for (int h = 1; h <= 5; ++h) {
            v += std::sin(2 * std::numbers::pi * 150.0 * h * t) / h;
        }
        x[static_cast<std::size_t>(a + i)] = static_cast<float>(0.3 * std::sin(std::numbers::pi * i / n) * v);
    }
    const tts::internal::HeldSound held =
        tts::internal::HoldSound(&x, kRate, 0.2, 0.35, 3.0, 7u, tts::kMaxSkipHoldFactor);
    EXPECT_LE(held.factor, tts::kMaxSkipHoldFactor + 1e-9);
    EXPECT_GT(held.factor, 3.5);
}

// The library's own attribute on a level is not the caller's.
TEST(SkipTest, ALevelsSkipAttributeIsRefused) {
    EXPECT_THROW(tts::internal::RefuseSkipLevels("Gone <level from=\"0.8\" skip=\"0\">far away</level> now."),
                 std::runtime_error);
    EXPECT_NO_THROW(tts::internal::RefuseSkipLevels("Gone <level from=\"0.8\">far away</level> now."));
}

}  // namespace
