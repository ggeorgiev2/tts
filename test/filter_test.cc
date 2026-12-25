// Individual filters, the pipeline, pronunciation, and both presets.
#include "tts/filter.h"
#include "tts/filter_factory.h"
#include "tts/filter_pipeline.h"
#include "tts/text.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

std::string WordsDir() {
    const char* value = std::getenv("TTS_TEST_WORDS");
    EXPECT_NE(value, nullptr);
    const std::string file = std::string(std::getenv("TEST_SRCDIR")) + "/" + (value != nullptr ? value : "");
    return std::filesystem::path(file).parent_path().string();
}

std::optional<tts::TextFilterApplyResult> Apply(const tts::TextFilterPtr& filter, const std::string& in) {
    return filter->Apply(in);
}

TEST(BibleVerseFilterTest, RewritesSimpleAndRangeReferences) {
    const auto f = tts::MakeBibleVerseFilter();
    const auto simple = Apply(f, "John 3:16 is often quoted.");
    ASSERT_TRUE(simple);
    EXPECT_EQ(simple->output, "John chapter 3 verse 16 is often quoted.");
    const auto range = Apply(f, "Psalm 23:1-4 is poetic.");
    ASSERT_TRUE(range);
    EXPECT_EQ(range->output, "Psalm chapter 23 verse 1 through 4 is poetic.");
}

TEST(BibleVerseFilterTest, LeavesUnknownBookAndClockTimesAlone) {
    const auto f = tts::MakeBibleVerseFilter();
    EXPECT_FALSE(Apply(f, "Widget 3:16 failed."));
    EXPECT_FALSE(Apply(f, "They left at 12:30."));
    EXPECT_FALSE(Apply(f, "the job 9:30 start"));
}

TEST(BibleVerseFilterTest, IndependentSpansPerReference) {
    const auto f = tts::MakeBibleVerseFilter();
    const auto r = Apply(f, "such verses, Isaiah 12:3, Proverbs 4:18, and Job 8:7.");
    ASSERT_TRUE(r);
    ASSERT_EQ(r->replacements.size(), 3u);
    EXPECT_EQ(r->input.substr(r->replacements[0].in_begin, r->replacements[0].in_end - r->replacements[0].in_begin),
              "Isaiah 12:3");
}

TEST(HourlyRateFilterTest, CentsAndDollarPhrases) {
    const auto f = tts::MakeHourlyRateFilter();
    EXPECT_EQ(Apply(f, "$0.01/hour")->output, "1 cent per hour");
    EXPECT_EQ(Apply(f, "$0.99/hour")->output, "99 cents per hour");
    EXPECT_EQ(Apply(f, "$1.50/hour")->output, "$1.50 per hour");
    EXPECT_EQ(Apply(f, "$10/hour")->output, "$10 per hour");
    EXPECT_EQ(Apply(f, "$5/month")->output, "$5 per month");
    EXPECT_FALSE(Apply(f, "between 1% and 4%, mostly around 1.7%"));
}

TEST(ScaledSuffixFilterTest, ExpandsScalesAndPlainDollarRuns) {
    const auto f = tts::MakeScaledSuffixFilter();
    EXPECT_EQ(Apply(f, "about 50k in repairs")->output, "about 50,000 in repairs");
    EXPECT_EQ(Apply(f, "average $50k garden repairs")->output, "average $50,000 garden repairs");
    EXPECT_EQ(Apply(f, "roughly 1.5k visitors")->output, "roughly 1,500 visitors");
    EXPECT_EQ(Apply(f, "about 2M people")->output, "about 2,000,000 people");
    EXPECT_FALSE(Apply(f, "drive 50km today"));
    EXPECT_EQ(Apply(f, "owed $50000 in garden repairs")->output, "owed $50,000 in garden repairs");
    EXPECT_FALSE(Apply(f, "owed $50,000 in garden repairs"));
    EXPECT_FALSE(Apply(f, "costs $500 each"));
    EXPECT_FALSE(Apply(f, "It is 30 m long"));
    EXPECT_FALSE(Apply(f, "Her 401k plan."));
}

TEST(TildeAboutFilterTest, RewritesTildeBeforeANumber) {
    const auto f = tts::MakeTildeAboutFilter();
    EXPECT_EQ(Apply(f, "~38%")->output, "about 38%");
    EXPECT_EQ(Apply(f, "roses (~ 40 %)")->output, "roses (about 40 %)");
    EXPECT_EQ(Apply(f, "lived ~20 years")->output, "lived about 20 years");
    EXPECT_EQ(Apply(f, "lived ~ 20 years")->output, "lived about 20 years");
    EXPECT_FALSE(Apply(f, "about 38 percent"));
}

TEST(CalendarYearFilterTest, SpeaksYearsAndLeavesOtherFourDigitRuns) {
    const auto f = tts::MakeCalendarYearFilter();
    EXPECT_EQ(Apply(f, "in 2016 here")->output, "in twenty sixteen here");
    EXPECT_EQ(Apply(f, "2000")->output, "two thousand");
    EXPECT_EQ(Apply(f, "2005")->output, "two thousand and five");
    EXPECT_EQ(Apply(f, "1999")->output, "nineteen ninety-nine");
    EXPECT_EQ(Apply(f, "1905")->output, "nineteen oh five");
    EXPECT_EQ(Apply(f, "1066")->output, "ten sixty-six");
    EXPECT_FALSE(Apply(f, "by 2,016 visitors"));
    EXPECT_FALSE(Apply(f, "code 0042"));
    EXPECT_EQ(Apply(f, "In 2016, we saw 26000")->output, "In twenty sixteen, we saw 26000");
}

TEST(SpokenNumbersFilterTest, SpellsIntegersAndOrdinalsLeavesSurfaceForms) {
    const auto f = tts::MakeSpokenNumbersFilter();
    EXPECT_EQ(Apply(f, "7")->output, "seven");
    EXPECT_EQ(Apply(f, "more than 26,000 bulbs")->output, "more than twenty-six thousand bulbs");
    EXPECT_EQ(Apply(f, "the 19th Amendment")->output, "the nineteenth Amendment");
    EXPECT_EQ(Apply(f, "1st")->output, "first");
    EXPECT_FALSE(Apply(f, "around 1.7%"));
    EXPECT_FALSE(Apply(f, "about 1.7 here"));
    EXPECT_FALSE(Apply(f, "Some 38% agreed."));
}

TEST(SurfaceNumbersFilterTest, SpellsDecimalsPercentsAndDollarAmounts) {
    const auto f = tts::MakeSurfaceNumbersFilter();
    EXPECT_EQ(Apply(f, "around 1.7%")->output, "around one point seven percent");
    EXPECT_EQ(Apply(f, "around 1.7 %")->output, "around one point seven percent");
    EXPECT_EQ(Apply(f, "about 1.7 here")->output, "about one point seven here");
    EXPECT_EQ(Apply(f, "Some 38% agreed.")->output, "Some thirty-eight percent agreed.");
    EXPECT_EQ(Apply(f, "average $50,000 garden repairs")->output, "average $fifty thousand garden repairs");
    EXPECT_EQ(Apply(f, "value 1,234.56 today")->output, "value one thousand two hundred and thirty-four point five six today");
}

TEST(PronunciationFilterTest, DefaultAndCustomRules) {
    const auto f = tts::MakePronunciationFilter(tts::DefaultPronunciationRules());
    EXPECT_EQ(Apply(f, "Mayor Nina BAS cites the rate.")->output, "Mayor Nina Bass cites the rate.");
    EXPECT_FALSE(Apply(f, "Nina Bass cites the rate."));
    EXPECT_EQ(Apply(f, "The finest mountain orchard ever produced.")->output,
              "The finest mountain orchard ever produce.");
    EXPECT_EQ(Apply(f, "Korra's path crosses an entirely new garden.")->output,
              "Cora's path crosses an entirely new garden.");
    EXPECT_EQ(Apply(f, "Korra waters the well-kept roses.")->output,
              "Cora waters the well-kept roses.");

    tts::SpeechTextOptions options;
    options.default_pronunciation = true;
    options.pronunciation = {{"BAS", "Basse"}};
    EXPECT_EQ(tts::ToSpeechText("Mayor Nina BAS.", options).spoken, "Mayor Nina Basse.");
}

TEST(PipelineTest, DefaultToSpeechTextKeepsEngineSurfaceForms) {
    tts::SpeechTextOptions options;
    options.words_dir = WordsDir();
    EXPECT_EQ(tts::ToSpeechText("Some 38% agreed.", options).spoken, "Some 38% agreed.");
    EXPECT_EQ(tts::ToSpeechText("about 1.7 here", options).spoken, "about 1.7 here");
    EXPECT_EQ(tts::ToSpeechText("She earns $50k.", options).spoken, "She earns $50,000.");
    EXPECT_EQ(tts::ToSpeechText("owed $50000", options).spoken, "owed $50,000");
    EXPECT_EQ(tts::ToSpeechText("In 2005.", options).spoken, "In two thousand and five.");
    EXPECT_EQ(tts::ToSpeechText("code 0042", options).spoken, "code 0042");
    EXPECT_EQ(tts::ToSpeechText("the 19th Amendment", options).spoken, "the nineteenth Amendment");
}

TEST(PipelineTest, TheSpokenOptionsSpellSurfaceNumbersAndPronunciation) {
    tts::SpeechTextOptions options;
    options.words_dir = WordsDir();
    options.default_pronunciation = true;
    options.spell_surface_numbers = true;
    EXPECT_EQ(tts::ToSpeechText("the figure is ~38%.", options).spoken, "the figure is about thirty-eight percent.");
    EXPECT_EQ(tts::ToSpeechText("$0.01/hour", options).spoken, "one cent per hour");
    EXPECT_EQ(tts::ToSpeechText("Mayor Nina BAS produced it.", options).spoken, "Mayor Nina Bass produce it.");
}

TEST(PipelineTest, RunFixedPointCompoundsHourlyThenNumbers) {
    const std::vector<tts::TextFilterPtr> filters = {tts::MakeHourlyRateFilter(), tts::MakeSpokenNumbersFilter()};
    const auto fp = tts::RunFixedPoint(filters, "$0.01/hour");
    EXPECT_EQ(fp.final_text, "one cent per hour");
    ASSERT_EQ(fp.steps.size(), 2u);
}

TEST(PipelineTest, CompactDiffAndHistoryRoundTrip) {
    const auto spans = tts::CompactDiffToSpans("$0.01/hour", "1 cent per hour");
    ASSERT_EQ(spans.size(), 1u);
    tts::TextStep step;
    step.name = "rate";
    step.input = "$0.01/hour";
    step.output = "1 cent per hour";
    step.spans = spans;
    const std::string json = tts::HistoryToJson(step.input, {step});
    const auto back = tts::HistoryFromJson(json);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].output, step.output);
    EXPECT_EQ(back[0].spans[0].in_end, spans[0].in_end);
}

TEST(PipelineTest, ToSpeechTextDoesNotNeedASecondPass) {
    tts::SpeechTextOptions options;
    options.words_dir = WordsDir();
    const tts::SpeechText once = tts::ToSpeechText("On 16 June 1915 the bridge opened.", options);
    const tts::SpeechText twice = tts::ToSpeechText(once.spoken, options);
    EXPECT_EQ(once.spoken, "On the sixteenth of June, nineteen fifteen the bridge opened.");
    EXPECT_EQ(twice.spoken, once.spoken);
    EXPECT_TRUE(twice.steps.empty());
}

}  // namespace
