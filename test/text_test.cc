// The text filters. test/text_cases.jsonl holds, for each text, the spoken text it must become,
// each step's spans and the map back.
#include "tts/text.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

std::string WordsDir() {
    const char* value = std::getenv("TTS_TEST_WORDS");
    EXPECT_NE(value, nullptr);
    const std::string file = std::string(std::getenv("TEST_SRCDIR")) + "/" + (value != nullptr ? value : "");
    return std::filesystem::path(file).parent_path().string();
}

/// The byte offset of code point `at` in `text`.
std::size_t Byte(const std::string& text, std::size_t at) {
    std::size_t i = 0;
    for (; i < text.size() && at > 0; ++i) {
        if ((static_cast<unsigned char>(text[i + 1 < text.size() ? i + 1 : i]) & 0xC0) != 0x80 || i + 1 == text.size()) {
            --at;
        }
    }
    return i;
}

tts::SpeechTextOptions Options(const std::string& language = "en") {
    tts::SpeechTextOptions options;
    options.language = language;
    options.words_dir = WordsDir();
    return options;
}

std::string Say(const std::string& text, const std::string& language = "en") {
    return tts::ToSpeechText(text, Options(language)).spoken;
}

TEST(TextTest, EveryRecordedCaseComesOutAsRecorded) {
    std::ifstream in("test/text_cases.jsonl");
    ASSERT_TRUE(in);
    std::string line;
    int cases = 0;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const nlohmann::json row = nlohmann::json::parse(line);
        const std::string text = row.at("text").get<std::string>();
        tts::SpeechTextOptions options = Options(row.at("language").get<std::string>());
        for (const auto& entry : row.value("lexicon", nlohmann::json::array())) {
            options.lexicon.push_back(tts::LexiconEntry{entry.at("word").get<std::string>(), entry.value("say", ""),
                                                        entry.value("phonemes", ""), entry.value("lang", "en")});
        }
        for (const auto& entry : row.value("say", nlohmann::json::array())) {
            const std::size_t begin = Byte(text, entry.at("pos").get<std::size_t>());
            const std::size_t end = Byte(text, entry.at("pos").get<std::size_t>() + entry.at("len").get<std::size_t>());
            options.say.push_back(tts::Replacement{begin, end - begin, entry.at("with").get<std::string>()});
        }
        const tts::SpeechText made = tts::ToSpeechText(text, options);
        EXPECT_EQ(made.spoken, row.at("spoken").get<std::string>()) << text;
        const nlohmann::json json = nlohmann::json::parse(tts::ToJson(made));
        nlohmann::json steps = nlohmann::json::array();
        for (const auto& step : json.at("steps")) {
            steps.push_back({{"name", step.at("name")}, {"spans", step.at("spans")}});
        }
        EXPECT_EQ(steps, row.at("steps")) << text;
        EXPECT_EQ(json.at("mapping"), row.at("mapping")) << text;
        ++cases;
    }
    EXPECT_GE(cases, 70);
}

TEST(TextTest, NumbersInWords) {
    EXPECT_EQ(tts::NumberInWords(7), "seven");
    EXPECT_EQ(tts::NumberInWords(21), "twenty-one");
    EXPECT_EQ(tts::NumberInWords(105), "one hundred and five");
    EXPECT_EQ(tts::NumberInWords(1891), "one thousand eight hundred and ninety-one");
    EXPECT_EQ(tts::NumberInWords(740000), "seven hundred and forty thousand");
    EXPECT_EQ(tts::NumberInWords(1000001), "one million and one");
    EXPECT_EQ(tts::OrdinalInWords(1), "first");
    EXPECT_EQ(tts::OrdinalInWords(12), "twelfth");
    EXPECT_EQ(tts::OrdinalInWords(21), "twenty-first");
    EXPECT_EQ(tts::OrdinalInWords(30), "thirtieth");
    EXPECT_EQ(tts::YearInWords(1891), "eighteen ninety-one");
    EXPECT_EQ(tts::YearInWords(1900), "nineteen hundred");
    EXPECT_EQ(tts::YearInWords(1905), "nineteen oh five");
    EXPECT_EQ(tts::YearInWords(2005), "two thousand and five");
    EXPECT_EQ(tts::YearInWords(2016), "twenty sixteen");
}

TEST(TextTest, ASpanMapsBackToTheReplacedText) {
    const std::string text = "On 16 June 1915 the bridge opened.";
    const tts::SpeechText made = tts::ToSpeechText(text, Options("en-GB"));
    ASSERT_EQ(made.spoken, "On the sixteenth of June, nineteen fifteen the bridge opened.");
    const auto source = [&](const std::string& word) {
        const std::size_t at = made.spoken.find(word);
        const auto [begin, end] = made.Source(at, at + word.size());
        return text.substr(begin, end - begin);
    };
    EXPECT_EQ(source("nineteen"), "16 June 1915");
    EXPECT_EQ(source("bridge"), "bridge");
    EXPECT_EQ(source("On"), "On");
    for (const tts::TextStep& step : made.steps) {
        for (const tts::TextSpan& span : step.spans) {
            EXPECT_NE(step.input.substr(span.in_begin, span.in_end - span.in_begin),
                      step.output.substr(span.out_begin, span.out_end - span.out_begin));
        }
    }
}

TEST(TextTest, AChapterAndVerse) {
    EXPECT_EQ(Say("As John 3:16 says."), "As John chapter three verse sixteen says.");
    EXPECT_EQ(Say("Read 1 Corinthians 13:4-7 aloud."), "Read first Corinthians chapter thirteen verse four through seven aloud.");
    EXPECT_EQ(Say("Psalm 23:1 and Romans 8:28."), "Psalm chapter twenty-three verse one and Romans chapter eight verse twenty-eight.");
    // A time after a name, or after a word that is no book, is not a verse.
    EXPECT_EQ(Say("He met Mark 3:15 p.m. sharp."), "He met Mark 3:15 p.m. sharp.");
    EXPECT_EQ(Say("They left at 12:30."), "They left at 12:30.");
    EXPECT_EQ(Say("the job 9:30 start"), "the job 9:30 start");
}

TEST(TextTest, ARate) {
    EXPECT_EQ(Say("It pays $15/hour."), "It pays $15 per hour.");
    EXPECT_EQ(Say("It costs $0.50/hour."), "It costs fifty cents per hour.");
    EXPECT_EQ(Say("It costs $0.01/hour."), "It costs one cent per hour.");
    EXPECT_EQ(Say("Only $5/month or $1,200/year."), "Only $5 per month or $1,200 per year.");
}

TEST(TextTest, AScaledAmount) {
    EXPECT_EQ(Say("She earns $50k."), "She earns $50,000.");
    EXPECT_EQ(Say("A $1.5M house."), "A $1,500,000 house.");
    EXPECT_EQ(Say("It has 50k users and 1.5M views."),
              "It has fifty thousand users and one million five hundred thousand views.");
    EXPECT_EQ(Say("Worth 2B."), "Worth two thousand million.");
    // Not a scale: a measure, a plan, a model number.
    EXPECT_EQ(Say("It is 30 m long and 5 km away."), "It is thirty m long and five km away.");
    EXPECT_EQ(Say("Her 401k plan."), "Her 401k plan.");
    EXPECT_EQ(Say("The X5M and a 10m rope."), "The X5M and a 10m rope.");
}

TEST(TextTest, ARangeOfPercentages) {
    EXPECT_EQ(Say("Between 10-15% of them."), "Between ten to fifteen percent of them.");
    EXPECT_EQ(Say("About 1.7–2.3 % a year."), "About 1.7 to 2.3 percent a year.");
    // One percentage is the engine's to read.
    EXPECT_EQ(Say("Some 38% agreed."), "Some 38% agreed.");
}

TEST(TextTest, AHandle) {
    EXPECT_EQ(tts::HandleReading("@MapleGate042", WordsDir()), "at Maple Gate 042");
    EXPECT_EQ(tts::HandleReading("@plantseedx", WordsDir()), "at plant seed X");
    EXPECT_EQ(tts::HandleReading("@qx_harbance", WordsDir()), "at Q X harbance");
    EXPECT_EQ(tts::Handles("Posts by @MapleGate042, a@b.com and @tromsooslo."),
              (std::vector<std::string>{"@MapleGate042", "@tromsooslo"}));
}

TEST(TextTest, AHandleNeedsTheWordCounts) {
    tts::SpeechTextOptions options;
    EXPECT_EQ(tts::ToSpeechText("In 1891.", options).spoken, "In eighteen ninety-one.");
    EXPECT_THROW(tts::ToSpeechText("By @plantseedx.", options), std::runtime_error);
}

TEST(TextTest, AnotherLanguageGetsTheLexiconOnly) {
    tts::SpeechTextOptions options = Options("fr");
    options.lexicon.push_back(tts::LexiconEntry{"Phelan", "Faylan", "", "fr"});
    EXPECT_EQ(tts::ToSpeechText("Nora Phelan, 1913.", options).spoken, "Nora Faylan, 1913.");
}

TEST(TextTest, TextWithNoNotationIsUnchanged) {
    const tts::SpeechText made = tts::ToSpeechText("I saw it.", Options());
    EXPECT_EQ(made.spoken, "I saw it.");
    EXPECT_TRUE(made.steps.empty());
    EXPECT_EQ(nlohmann::json::parse(tts::ToJson(made)).at("mapping"), nullptr);
}

TEST(TextTest, TheFiltersAreListedInOrder) {
    const std::vector<std::string> names = tts::TextFilters("en");
    ASSERT_GE(names.size(), 10U);
    EXPECT_EQ(names.front(), "lexicon");
    EXPECT_EQ(names.back(), "number");
    EXPECT_EQ(tts::TextFilters("fr"), std::vector<std::string>{"lexicon"});
}

}  // namespace

TEST(TextTest, VoiceTagsReachTheEngineAsWritten) {
    // No filter reads the 0.35 in share="0.35" or the tag's words.
    const std::string text = "In 1912 he said <voice like=\"emma\" share=\"0.35\" speed=\"0.9\">call 2 men</voice>.";
    const tts::SpeechText out = tts::ToSpeechText(text);
    EXPECT_NE(out.spoken.find("<voice like=\"emma\" share=\"0.35\" speed=\"0.9\">"), std::string::npos) << out.spoken;
    EXPECT_NE(out.spoken.find("</voice>"), std::string::npos) << out.spoken;
}

TEST(TextTest, MarkTagsReachTheEngineAsWritten) {
    const std::string text =
        "In 1912 she was late, <level from=\"0.8\" to=\"0.5\"><hold seconds=\"0.55\">uh</hold> 2 men,</level> tired.";
    const tts::SpeechText out = tts::ToSpeechText(text);
    for (const char* tag : {"<level from=\"0.8\" to=\"0.5\">", "<hold seconds=\"0.55\">", "</hold>", "</level>"}) {
        EXPECT_NE(out.spoken.find(tag), std::string::npos) << tag << " in " << out.spoken;
    }
    EXPECT_NE(out.spoken.find("two men"), std::string::npos) << out.spoken;
}

TEST(TextTest, BuiltInEnglishLexiconIsAppliedByDefault) {
    EXPECT_EQ(tts::ToSpeechText("Scott Bessent spoke.").spoken, "Scott [Bessent](/bˈɛsᵊnt/) spoke.");
    EXPECT_EQ(tts::ToSpeechText("Bessent's plan.").spoken, "[Bessent](/bˈɛsᵊnt/)'s plan.");
    EXPECT_EQ(tts::ToSpeechText("Mary Phagan.").spoken, "Mary Faygan.");
    EXPECT_EQ(tts::ToSpeechText("Dario Amodei.").spoken, "Dario [Amodei](/ˌɑmOdˈA/).");
    EXPECT_EQ(tts::ToSpeechText("The DOC filing.").spoken, "The D O C filing.");
    tts::SpeechTextOptions gb;
    gb.language = "en-gb";
    EXPECT_EQ(tts::ToSpeechText("Changpeng Zhao.", gb).spoken, "Changpeng [Zhao](/ʤˈW/).");
    EXPECT_GE(tts::DefaultLexicon().size(), 34u);
}

TEST(TextTest, ACallersLexiconEntryReplacesTheBuiltInOne) {
    tts::SpeechTextOptions options;
    options.lexicon.push_back(tts::LexiconEntry{"Bessent", "Bessunt", "", "en"});
    EXPECT_EQ(tts::ToSpeechText("Scott Bessent.", options).spoken, "Scott Bessunt.");
    // Other built-in entries still apply beside the caller's.
    EXPECT_EQ(tts::ToSpeechText("Mary Phagan.", options).spoken, "Mary Faygan.");
}

TEST(TextTest, AnotherLanguageDoesNotGetTheBuiltInEnglishLexicon) {
    tts::SpeechTextOptions options;
    options.language = "fr";
    EXPECT_EQ(tts::ToSpeechText("Scott Bessent.", options).spoken, "Scott Bessent.");
}
