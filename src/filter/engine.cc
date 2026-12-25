// English text-filter rules: handles, addresses, notation, years and numbers.
#include "text_internal.h"
#include "tts/text.h"
#include "filter/regex.h"
#include "filter/words.h"
#include "filter/engine.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace tts {
namespace filter_internal {

using internal::Segmenter;

// ---------------------------------------------------------------- the notation

const std::vector<std::string> kMonths = {"January", "February", "March",     "April",   "May",      "June",
                                          "July",    "August",   "September", "October", "November", "December"};
const std::string kMonth = Join(kMonths, "|");

const std::vector<std::pair<std::string, std::string>> kMonthAbbreviations = [] {
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& month : kMonths) {
        if (month != "May") {
            out.emplace_back(month.substr(0, 3), month);
        }
    }
    out.emplace_back("Sept", "September");
    return out;
}();
// A title only before a name, a suffix only after one, "No." only before a number. The engine
// reads Dr., Mr., Mrs., Ms. and St. itself.
const std::vector<std::pair<std::string, std::string>> kTitles = {
    {"Sen", "Senator"},  {"Rep", "Representative"}, {"Gov", "Governor"},  {"Gen", "General"},  {"Lt", "Lieutenant"},
    {"Col", "Colonel"},  {"Capt", "Captain"},       {"Sgt", "Sergeant"},  {"Prof", "Professor"}};
const std::vector<std::pair<std::string, std::string>> kSuffixes = {{"Jr", "Junior"}, {"Sr", "Senior"}};
// Words a filing writes short with no full stop ("Natl Forestry Council", "Orchards - Dept of").
const std::vector<std::pair<std::string, std::string>> kShortWords = {{"Dept", "Department"}, {"Natl", "National"}};

std::string Keys(const std::vector<std::pair<std::string, std::string>>& pairs, bool escape = false) {
    std::vector<std::string> keys;
    for (const auto& [key, value] : pairs) {
        keys.push_back(escape ? Escape(key) : key);
    }
    return Join(keys, "|");
}

const std::string& Value(const std::vector<std::pair<std::string, std::string>>& pairs, const std::string& key) {
    for (const auto& [k, value] : pairs) {
        if (k == key) {
            return value;
        }
    }
    throw std::logic_error("tts: no reading for " + key);
}

// A member of Congress's party and state, as the press writes it: "(R-Fla.)", "(D-Mass)".
const std::vector<std::pair<std::string, std::string>> kParties = {
    {"R", "Republican"}, {"D", "Democrat"}, {"I", "Independent"}};
const std::vector<std::pair<std::string, std::string>> kPartyStates = {
    {"Ala", "Alabama"},      {"Alaska", "Alaska"},     {"Ariz", "Arizona"},       {"Ark", "Arkansas"},
    {"Calif", "California"}, {"Colo", "Colorado"},     {"Conn", "Connecticut"},   {"Del", "Delaware"},
    {"Fla", "Florida"},      {"Ga", "Georgia"},        {"Hawaii", "Hawaii"},      {"Idaho", "Idaho"},
    {"Ill", "Illinois"},     {"Ind", "Indiana"},       {"Iowa", "Iowa"},          {"Kan", "Kansas"},
    {"Ky", "Kentucky"},      {"La", "Louisiana"},      {"Maine", "Maine"},        {"Md", "Maryland"},
    {"Mass", "Massachusetts"}, {"Mich", "Michigan"},   {"Minn", "Minnesota"},     {"Miss", "Mississippi"},
    {"Mo", "Missouri"},      {"Mont", "Montana"},      {"Neb", "Nebraska"},       {"Nev", "Nevada"},
    {"N.H", "New Hampshire"}, {"N.J", "New Jersey"},   {"N.M", "New Mexico"},     {"N.Y", "New York"},
    {"N.C", "North Carolina"}, {"N.D", "North Dakota"}, {"Ohio", "Ohio"},         {"Okla", "Oklahoma"},
    {"Ore", "Oregon"},       {"Pa", "Pennsylvania"},   {"R.I", "Rhode Island"},   {"S.C", "South Carolina"},
    {"S.D", "South Dakota"}, {"Tenn", "Tennessee"},    {"Texas", "Texas"},        {"Utah", "Utah"},
    {"Vt", "Vermont"},       {"Va", "Virginia"},       {"Wash", "Washington"},    {"W.Va", "West Virginia"},
    {"Wis", "Wisconsin"},    {"Wyo", "Wyoming"}};
// A federal district court in a citation: "N.D. Cal." is "Northern District of California".
const std::vector<std::pair<std::string, std::string>> kCourtDistricts = {
    {"N", "Northern"}, {"S", "Southern"}, {"E", "Eastern"}, {"W", "Western"}, {"C", "Central"}, {"M", "Middle"}};
const std::vector<std::pair<std::string, std::string>> kCourtStates = {
    {"Cal.", "California"},  {"N.Y.", "New York"}, {"Tex.", "Texas"},      {"Ill.", "Illinois"},      {"Fla.", "Florida"},
    {"Pa.", "Pennsylvania"}, {"Va.", "Virginia"},  {"Ga.", "Georgia"},     {"Wash.", "Washington"},   {"Mass.", "Massachusetts"}};
// How a top-level domain is said.
const std::vector<std::pair<std::string, std::string>> kDomains = {
    {"com", "com"}, {"org", "org"}, {"net", "net"}, {"gov", "gov"}, {"edu", "E D U"},
    {"io", "I O"},  {"ai", "A I"},  {"uk", "U K"},  {"us", "U S"}};
const std::unordered_set<std::string> kRomanBefore = {"Chapter", "Book", "Part", "Volume", "Act"};
// Words that introduce a time: "at 2.40" is a time, not a decimal.
const std::vector<std::string> kBeforeTime = {"at",   "about", "between", "and",    "until", "till", "to",
                                              "from", "by",    "after",   "before", "past",  "nearly"};
// The books of the Bible, for a chapter and verse ("John 3:16").
const std::vector<std::string> kBooks = {
    "Genesis",   "Exodus",   "Leviticus", "Numbers",      "Deuteronomy", "Joshua",     "Judges",    "Ruth",
    "Ezra",      "Nehemiah", "Esther",    "Job",          "Psalms",      "Psalm",      "Proverbs",  "Ecclesiastes",
    "Isaiah",    "Jeremiah", "Ezekiel",   "Daniel",       "Hosea",       "Joel",       "Amos",      "Obadiah",
    "Jonah",     "Micah",    "Nahum",     "Habakkuk",     "Zephaniah",   "Haggai",     "Zechariah", "Malachi",
    "Matthew",   "Mark",     "Luke",      "John",         "Acts",        "Romans",     "Galatians", "Ephesians",
    "Philippians", "Colossians", "Titus", "Philemon",     "Hebrews",     "James",      "Jude",      "Revelation"};
const std::vector<std::string> kNumberedBooks = {"Samuel",      "Kings",         "Chronicles", "Corinthians",
                                                 "Thessalonians", "Timothy",     "Peter",      "John"};

// What may not stand before a free-standing number: part of a word, a figure, money, a tag.
#define TTS_NOT_BEFORE_NUMBER R"re((?<![\w.,:/$£#@–-]))re"

struct Patterns {
    Regex address{
        R"re((?<![\w@/.-])(?:https?://)?(?:([a-z0-9._%+-]+)@)?((?:[a-z0-9-]+\.)+(?:com|org|net|gov|edu|io|ai|uk|us)))re"
        R"re(((?:/[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)*)*)/?)re"
        // The whole token: what follows is a space, closing punctuation, or a full stop that ends it.
        R"re((?=[\s),;:!?]|\.(?:\s|$)|$))re"};
    Regex handle{R"re((?<![\w@])@([A-Za-z0-9_]+))re"};
    Regex handle_part{R"re([A-Z]+(?![a-z])|[A-Z]?[a-z]+|\d+)re"};
    Regex abbreviation{R"re(\b()re" + Keys(kMonthAbbreviations) + R"re()\b\.?(?= \d))re"
                       R"re(|\b()re" + Keys(kTitles) + R"re()\.(?= [A-Z]))re"
                       R"re(|(?:(?<=[A-Za-z] )|(?<=[A-Za-z], ))()re" + Keys(kSuffixes) + R"re()\.)re"
                       R"re(|\b(No)\.(?= \d))re"
                       R"re(|\b()re" + Keys(kShortWords) + R"re()\b(?:\.(?= \w))?)re"};
    Regex blank{R"re(\s*\z)re"};
    Regex new_sentence{R"re(\s+[A-Z“"])re"};
    // A US federal docket number: "4:21-cv-27953" is read "4 21 C V 2 7 9 5 3" (office, year, type,
    // and the case number digit by digit: a serial, not a quantity).
    Regex docket{R"re(\b(\d{1,2}):(\d{2})-([a-z]{2})-(\d+)\b)re"};
    Regex court{R"re(\b([NSEWCM])\.D\. ()re" + Keys(kCourtStates, true) + R"re()(?!\w))re"};
    Regex party = [] {
        std::vector<std::pair<std::string, std::string>> states = kPartyStates;
        std::stable_sort(states.begin(), states.end(),
                         [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        return Regex(R"re(\(([RDI])-()re" + Keys(states, true) + R"re()\.?\))re");
    }();
    // An evidence number ("E-44"): the engine can take its hyphen for a quotation mark and then
    // says nothing for the number, so the hyphen is dropped ("E 44").
    Regex evidence{R"re((?<![\w-])E-(\d+)(?![\w-]|[.,:]\d))re"};
    // A chapter and verse: "John 3:16", "1 Corinthians 13:4-7". Not a clock time after a name.
    Regex verse{R"re((?<![\w:])((?:[1-3] ?(?:)re" + Join(kNumberedBooks, "|") + R"re())|(?:)re" + Join(kBooks, "|") +
                R"re()) (\d{1,3}):(\d{1,3})(?:[-–](\d{1,3}))?(?![\w:]|[.,:]\d|\s?[ap]\.?m\b))re"};
    // A rate: "$15/hour" is "$15 per hour", and under a dollar it is in cents.
    Regex rate{R"re(\$(\d[\d,]*(?:\.\d+)?)/(hour|hr|day|week|month|year)\b)re"};
    // An amount with a scale letter: "$50k" is "$50,000", "1.5M" is "1,500,000". With no currency
    // sign only k, K, M and B count, and never "401k".
    Regex scaled_money{R"re((?<![\w.,])([$£€])(\d+(?:\.\d+)?)([kKmMbB])(?![\w'’]))re"};
    Regex scaled{TTS_NOT_BEFORE_NUMBER R"re((?!0\d)(\d+(?:\.\d+)?)([kKMB])(?![\w'’-]|\(k\)))re"};
    // "$50000" is "$50,000": a dollar amount of four digits or more, written without commas.
    Regex dollar_group{R"re(\$(\d{4,})(?:\.(\d+))?(?![\d,]))re"};
    // A range of percentages: "10-15%" is "10 to 15 percent".
    Regex percent_range{TTS_NOT_BEFORE_NUMBER
                        R"re((\d[\d,]*(?:\.\d+)?)\s?[-–]\s?(\d[\d,]*(?:\.\d+)?)\s?%)re"};
    // An ISO date, with or without a clock time after a space or a T: "2026-11-09 17:07:15".
    Regex date_iso{R"re((?<![\w./:-])(\d{4})-(0[1-9]|1[0-2])-(0[1-9]|[12]\d|3[01]))re"
                   R"re((?:[ T]([01]\d|2[0-3]):([0-5]\d)(?::([0-5]\d))?)?(?![\w/-]|[.,:]\d))re"};
    // A date in figures, as a US filing writes it: month, day, year ("3/9/2026" is March 9). Where
    // the first number cannot be a month it is the day ("23/9/2026").
    Regex date_slash{R"re((?<![\w/])(\d{1,2})/(\d{1,2})/(\d{4})(?![\w/]))re"};
    Regex tilde{R"re(~\s?(?=\d))re"};
    Regex money{R"re(£(\d+)(?:\s+(\d+)s\.?)?(?:\s+(\d+)d\.?)?)re"};
    Regex date_dmy{R"re(\b(\d{1,2}) ()re" + kMonth + R"re(),? (\d{4})\b)re"};
    Regex date_mdy{R"re(\b()re" + kMonth + R"re() (\d{1,2}),? (\d{4})\b)re"};
    // A month and day with no year ("December 1").
    Regex date_md{R"re(\b()re" + kMonth + R"re() (\d{1,2})(?!\d|[.:]\d|,? \d{4}|st|nd|rd|th))re"};
    // Not before an apostrophe or a letter: "Madame L'Amoureux" is not a numeral.
    Regex roman{R"re(\b([A-Z][a-z]+) ([IVXLC]{1,6})(?![\w'’]))re"};
    Regex roman_form{R"re(C{0,3}(XC|XL|L?X{0,3})(IX|IV|V?I{0,3}))re"};
    // A British dotted clock time ("2.40", "11.30") in a time context: before a.m. or p.m., or
    // after a word that introduces a time.
    Regex clock = [] {
        std::vector<std::string> before;
        for (const std::string& word : kBeforeTime) {
            std::string capital = word;
            capital[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(capital[0])));
            before.push_back("(?<=\\b" + word + " )|(?<=\\b" + capital + " )");
        }
        return Regex("(?:" + Join(before, "|") + R"re()([01]?\d|2[0-3])\.([0-5]\d)\b)re"
                     R"re(|\b([01]?\d|2[0-3])\.([0-5]\d)(?=\s?[ap]\.m\.))re");
    }();
    Regex meridiem{R"re(\s?[ap]\.m\.)re"};
    // A half, a quarter or three quarters, alone or after a whole number: "19 1/2", "1/4".
    Regex fraction{R"re(\b(?:(\d+)\s+)?([13])/([24])\b)re"};
    Regex decade{R"re(\b(1[0-9]\d0|20\d0)s\b)re"};
    Regex year_range{R"re(\b(1[0-9]\d\d|20\d\d)[–-](1[0-9]\d\d|20\d\d|\d\d)\b)re"};
    // A year: a free-standing four-digit run from 1000 to 2099. A comma-grouped number ("2,016")
    // or a longer run is a cardinal, left to the number filter.
    Regex year{TTS_NOT_BEFORE_NUMBER R"re((1\d\d\d|20\d\d)(?![\w%°'’/]|[.,:]\d))re"};
    // A free-standing whole number or ordinal: not part of an identifier ("QX370", "8-K"), a
    // decimal, a time ("12:30"), a percentage, money in dollars or a measure ("42°"), and not one
    // written with a leading zero ("007"). The engine reads those.
    Regex number{TTS_NOT_BEFORE_NUMBER
                 R"re((?!0\d)(\d{1,3}(?:,\d{3})+|\d+)(st|nd|rd|th)?(?![\w%°'’/–-]|[.,:]\d))re"};
    Regex vowel{R"re([aeiouy])re"};
};

const Patterns& P() {
    static const Patterns patterns;
    return patterns;
}

// ---------------------------------------------------------------- handles and addresses

// A piece of a split run counts as a word when it has three letters or more and is in the word
// list, or is a name the corpus knows well enough: four letters and a million uses ("oslo"), or
// five or more letters and ten thousand ("tromso"). Fragments such as "ance" or "harb" do not,
// and the run stays whole.
std::optional<std::vector<std::string>> SegmentRun(const std::string& run, const std::string& words_dir) {
    const Segmenter& segmenter = Segmenter::For(words_dir);
    std::vector<std::string> pieces = segmenter.Segment(run);
    if (pieces.size() < 2) {
        return std::nullopt;
    }
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        const std::string& piece = pieces[n];
        if (piece.size() == 1) {
            if (n != pieces.size() - 1) {
                return std::nullopt;
            }
            continue;
        }
        if (piece.size() == 2) {
            // Two letters split too freely ("toravelimo" as "to rave limo").
            return std::nullopt;
        }
        const double count = segmenter.Count(piece);
        const bool known = segmenter.IsWord(piece) || (piece.size() >= 5 && count >= 10000) ||
                           (piece.size() >= 4 && count >= 1000000);
        if (!known) {
            return std::nullopt;
        }
    }
    for (std::string& piece : pieces) {
        if (piece.size() == 1) {
            piece = Upper(piece);
        }
    }
    return pieces;
}

/// "@handle" as "at" and its words: split at underscores, case changes and digit runs; an
/// all-lowercase run split into words when every piece is one ("plantseedx" as "plant seed X"); a run
/// with no vowel spelled ("qx" as "Q X"); any other run kept whole and read as a name.
std::string ReadHandle(const std::string& handle, const std::string& words_dir) {
    std::string body = handle;
    body.erase(0, body.find_first_not_of('@') == std::string::npos ? body.size() : body.find_first_not_of('@'));
    std::replace(body.begin(), body.end(), '_', ' ');
    std::vector<std::string> out;
    for (const Match& match : P().handle_part.FindAll(body)) {
        const std::string part = match.Group();
        if (IsAsciiLower(part) && !P().vowel.Search(part)) {
            for (const char c : part) {
                out.push_back(Upper(std::string(1, c)));
            }
        } else if (IsAsciiLower(part)) {
            const std::optional<std::vector<std::string>> split = SegmentRun(part, words_dir);
            if (split) {
                out.insert(out.end(), split->begin(), split->end());
            } else {
                out.push_back(part);
            }
        } else {
            out.push_back(part);
        }
    }
    return "at " + Join(out, " ");
}

/// One piece of an address as words: a run of English words split ("gardenlibrary" as "garden
/// library"), a short run that is no word spelled ("api" as "A P I"), anything else kept.
std::string AddressPart(const std::string& part, const std::string& words_dir) {
    std::vector<std::string> words;
    std::string piece;
    const auto take = [&] {
        if (piece.empty()) {
            return;
        }
        const std::optional<std::vector<std::string>> split =
            IsAsciiAlpha(piece) ? SegmentRun(piece, words_dir) : std::nullopt;
        if (split) {
            words.insert(words.end(), split->begin(), split->end());
        } else if (IsAsciiAlpha(piece) && piece.size() <= 3 && !Segmenter::For(words_dir).IsWord(piece)) {
            for (const char c : piece) {
                words.push_back(Upper(std::string(1, c)));
            }
        } else {
            words.push_back(piece);
        }
        piece.clear();
    };
    for (const char c : part) {
        if (c == '-' || c == '_') {
            take();
        } else {
            piece.push_back(c);
        }
    }
    take();
    return Join(words, " ");
}

std::string AddressParts(const std::string& dotted, const std::string& words_dir) {
    std::vector<std::string> said;
    for (const std::string& part : Split(dotted, '.')) {
        said.push_back(AddressPart(part, words_dir));
    }
    return Join(said, " dot ");
}

// ---------------------------------------------------------------- the filters

std::optional<std::string> ReadAddress(const Match& m, const std::string& words_dir) {
    std::vector<std::string> names = Split(m.Group(2), '.');
    const std::string domain = names.back();
    names.pop_back();
    std::vector<std::string> said;
    for (const std::string& name : names) {
        said.push_back(AddressPart(name, words_dir));
    }
    said.push_back(Value(kDomains, domain));
    std::string spoken = Join(said, " dot ");
    if (m.Has(1)) {
        spoken = AddressParts(m.Group(1), words_dir) + " at " + spoken;
    }
    for (const std::string& piece : Split(m.Group(3), '/')) {
        if (!piece.empty()) {
            spoken += " slash " + AddressParts(piece, words_dir);
        }
    }
    return spoken;
}

std::optional<std::string> ReadAbbreviation(const Match& m) {
    if (m.Has(5)) {
        return Value(kShortWords, m.Group(5));
    }
    if (m.Has(1)) {
        return Value(kMonthAbbreviations, m.Group(1));
    }
    if (m.Has(2)) {
        return Value(kTitles, m.Group(2));
    }
    if (m.Has(4)) {
        return std::string("Number");
    }
    // The full stop also ends the sentence when the text ends there or a new sentence starts.
    const bool ends = P().blank.Search(*m.subject, m.End(), true) || P().new_sentence.Search(*m.subject, m.End(), true);
    return Value(kSuffixes, m.Group(3)) + (ends ? "." : "");
}

std::optional<std::string> ReadVerse(const Match& m) {
    std::string book = m.Group(1);
    if (book[0] >= '1' && book[0] <= '3') {
        // "1 Corinthians" is said "First Corinthians".
        book = OrdinalDigits(static_cast<std::uint64_t>(book[0] - '0')) + " " + book.substr(book.find_first_not_of(' ', 1));
    }
    std::string out = book + " chapter " + m.Group(2) + " verse " + m.Group(3);
    if (m.Has(4)) {
        out += " through " + m.Group(4);
    }
    return out;
}

std::optional<std::string> ReadRate(const Match& m) {
    const std::string unit = m.Group(2) == "hr" ? "hour" : m.Group(2);
    const std::string amount = m.Group(1);
    const double value = std::strtod(amount.c_str(), nullptr);
    if (amount.find(',') == std::string::npos && value < 1.0 && value > 0.0) {
        const long cents = std::lround(value * 100.0);
        return std::to_string(cents) + (cents == 1 ? " cent per " : " cents per ") + unit;
    }
    return "$" + amount + " per " + unit;
}

std::optional<std::string> Scale(const std::string& figure, char letter) {
    const double multiplier = letter == 'k' || letter == 'K' ? 1e3 : letter == 'm' || letter == 'M' ? 1e6 : 1e9;
    const double value = std::strtod(figure.c_str(), nullptr) * multiplier;
    if (!(value < 1e18)) {
        return std::nullopt;
    }
    return Grouped(static_cast<std::uint64_t>(std::llround(value)));
}

std::optional<std::string> ReadScaledMoney(const Match& m) {
    const std::optional<std::string> amount = Scale(m.Group(2), m.Group(3)[0]);
    return amount ? std::optional<std::string>(m.Group(1) + *amount) : std::nullopt;
}

std::optional<std::string> ReadScaled(const Match& m) {
    if (m.Group(1) == "401" && (m.Group(2) == "k" || m.Group(2) == "K")) {
        return std::nullopt;  // the retirement plan
    }
    return Scale(m.Group(1), m.Group(2)[0]);
}

std::optional<std::string> ReadDateIso(const Match& m) {
    std::string out = kMonths[Int(m.Group(2)) - 1] + " " + OrdinalDigits(Int(m.Group(3))) + ", " + m.Group(1);
    if (!m.Has(4)) {
        return out;
    }
    // A 24-hour time, said with its seconds: "17:07:15" is "17 oh 7 and 15 seconds".
    const std::uint64_t h = Int(m.Group(4));
    const std::uint64_t min = Int(m.Group(5));
    const std::uint64_t sec = m.Has(6) ? Int(m.Group(6)) : 0;
    out += ", " + std::to_string(h) + " " +
           (min == 0 ? "hundred" : min < 10 ? "oh " + std::to_string(min) : std::to_string(min));
    if (sec != 0) {
        out += " and " + std::to_string(sec) + (sec == 1 ? " second" : " seconds");
    }
    return out;
}

std::optional<std::string> ReadDateSlash(const Match& m) {
    const std::uint64_t first = Int(m.Group(1));
    const std::uint64_t second = Int(m.Group(2));
    const std::uint64_t month = first > 12 ? second : first;
    const std::uint64_t day = first > 12 ? first : second;
    if (!(month >= 1 && month <= 12 && day >= 1 && day <= 31)) {
        return std::nullopt;
    }
    return kMonths[month - 1] + " " + OrdinalDigits(day) + ", " + m.Group(3);
}

/// "£5 10s. 6d." is "5 pounds, 10 shillings and 6 pence" (the number filter spells them).
std::optional<std::string> ReadMoney(const Match& m) {
    std::vector<std::string> parts = {m.Group(1) + (m.Group(1) == "1" ? " pound" : " pounds")};
    if (m.Has(2)) {
        parts.push_back(m.Group(2) + (m.Group(2) == "1" ? " shilling" : " shillings"));
    }
    if (m.Has(3)) {
        parts.push_back(m.Group(3) + (m.Group(3) == "1" ? " penny" : " pence"));
    }
    if (parts.size() == 1) {
        return parts[0];
    }
    const std::string last = parts.back();
    parts.pop_back();
    return Join(parts, ", ") + " and " + last;
}

int RomanValue(const std::string& numeral) {
    const auto value = [](char c) {
        return c == 'I' ? 1 : c == 'V' ? 5 : c == 'X' ? 10 : c == 'L' ? 50 : 100;
    };
    int total = 0;
    for (std::size_t i = 0; i < numeral.size(); ++i) {
        const int here = value(numeral[i]);
        const int next = i + 1 < numeral.size() ? value(numeral[i + 1]) : 0;
        total += next > here ? -here : here;
    }
    return total;
}

std::optional<std::string> ReadRoman(const Match& m) {
    const std::string name = m.Group(1);
    const std::string numeral = m.Group(2);
    if (!P().roman_form.Full(numeral)) {
        return std::nullopt;
    }
    // One letter is an initial or a name ("Howard C", "On X") unless a heading word precedes it.
    const bool heading = kRomanBefore.count(name) != 0;
    if (numeral.size() == 1 && !heading) {
        return std::nullopt;
    }
    const auto value = static_cast<std::uint64_t>(RomanValue(numeral));
    return heading ? name + " " + std::to_string(value) : name + " the " + OrdinalDigits(value);
}

/// "2.40" is "2 40"; "4.00" is "4 o'clock"; "1.05" is "1 oh 5" (the number filter spells them).
std::optional<std::string> ReadClock(const Match& m) {
    const std::uint64_t h = Int(m.Has(1) ? m.Group(1) : m.Group(3));
    const std::uint64_t min = Int(m.Has(1) ? m.Group(2) : m.Group(4));
    if (min == 0) {
        // "4.00 p.m." is "four p.m."; "at 4.00" alone is "four o'clock".
        return P().meridiem.Search(*m.subject, m.End(), true) ? std::to_string(h) : std::to_string(h) + " o'clock";
    }
    return std::to_string(h) + " " + (min < 10 ? "oh " + std::to_string(min) : std::to_string(min));
}

std::optional<std::string> ReadFraction(const Match& m) {
    const std::string top = m.Group(2);
    const std::string bottom = m.Group(3);
    const char* part = top == "1" && bottom == "2"   ? "a half"
                       : top == "1" && bottom == "4" ? "a quarter"
                       : top == "3" && bottom == "4" ? "three quarters"
                                                     : nullptr;
    if (part == nullptr) {
        return std::nullopt;
    }
    return m.Has(1) ? m.Group(1) + " and " + part : std::string(part);
}

/// "1890s" is "eighteen nineties"; "1900s" is "nineteen hundreds".
std::optional<std::string> ReadDecade(const Match& m) {
    const std::string spoken = Year(Int(m.Group(1)));
    const std::size_t at = spoken.rfind(' ');
    const std::string head = at == std::string::npos ? "" : spoken.substr(0, at + 1);
    const std::string last = at == std::string::npos ? spoken : spoken.substr(at + 1);
    return head + (last.back() == 'y' ? last.substr(0, last.size() - 1) + "ies" : last + "s");
}

/// "1912–13" is "nineteen twelve to thirteen".
std::optional<std::string> ReadYearRange(const Match& m) {
    const std::string end = m.Group(2);
    return Year(Int(m.Group(1))) + " to " + (end.size() == 4 ? Year(Int(end)) : Words(Int(end)));
}

std::optional<std::string> ReadNumber(const Match& m) {
    const std::optional<std::uint64_t> n = Number(m.Group(1));
    if (!n) {
        return std::nullopt;
    }
    return m.Has(2) ? Ordinal(*n) : Words(*n);
}

/// The English layers, in order (the lexicon comes before all of them).
std::vector<Filter> EnglishFilters(const std::string& words_dir) {
    const Patterns& p = P();
    return {
        // Words.
        {"address", &p.address, [words_dir](const Match& m) { return ReadAddress(m, words_dir); }},
        {"handle", &p.handle,
         [words_dir](const Match& m) { return std::optional<std::string>(ReadHandle(m.Group(), words_dir)); }},
        {"abbreviation", &p.abbreviation, ReadAbbreviation},
        // Notation: writes digits, spells none.
        {"docket", &p.docket,
         [](const Match& m) {
             std::string out = m.Group(1) + " " + m.Group(2);
             for (const char c : m.Group(3)) {
                 out += std::string(" ") + static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
             }
             for (const char c : m.Group(4)) {
                 out += std::string(" ") + c;
             }
             return std::optional<std::string>(out);
         }},
        {"court", &p.court,
         [](const Match& m) {
             return std::optional<std::string>(Value(kCourtDistricts, m.Group(1)) + " District of " +
                                               Value(kCourtStates, m.Group(2)));
         }},
        {"party", &p.party,
         [](const Match& m) {
             return std::optional<std::string>("(" + Value(kParties, m.Group(1)) + " of " +
                                               Value(kPartyStates, m.Group(2)) + ")");
         }},
        {"evidence", &p.evidence, [](const Match& m) { return std::optional<std::string>("E " + m.Group(1)); }},
        {"verse", &p.verse, ReadVerse},
        {"rate", &p.rate, ReadRate},
        {"scaled", &p.scaled_money, ReadScaledMoney},
        {"scaled", &p.scaled, ReadScaled},
        {"scaled", &p.dollar_group,
         [](const Match& m) {
             const std::optional<std::uint64_t> n = Number(m.Group(1));
             if (!n) {
                 return std::optional<std::string>{};
             }
             std::string out = "$" + Grouped(*n);
             if (m.Has(2)) {
                 out += "." + m.Group(2);
             }
             return std::optional<std::string>(out);
         }},
        {"percent range", &p.percent_range,
         [](const Match& m) { return std::optional<std::string>(m.Group(1) + " to " + m.Group(2) + " percent"); }},
        {"date", &p.date_iso, ReadDateIso},
        {"date", &p.date_slash, ReadDateSlash},
        {"tilde", &p.tilde, [](const Match&) { return std::optional<std::string>("about "); }},
        {"money", &p.money, ReadMoney},
        {"date", &p.date_dmy,
         [](const Match& m) {
             return std::optional<std::string>("the " + OrdinalDigits(Int(m.Group(1))) + " of " + m.Group(2) + ", " +
                                               m.Group(3));
         }},
        {"date", &p.date_mdy,
         [](const Match& m) {
             return std::optional<std::string>(m.Group(1) + " " + OrdinalDigits(Int(m.Group(2))) + ", " + m.Group(3));
         }},
        {"date", &p.date_md,
         [](const Match& m) {
             return std::optional<std::string>(m.Group(1) + " " + OrdinalDigits(Int(m.Group(2))));
         }},
        {"roman", &p.roman, ReadRoman},
        {"clock", &p.clock, ReadClock},
        {"fraction", &p.fraction, ReadFraction},
        // Years.
        {"decade", &p.decade, ReadDecade},
        {"year range", &p.year_range, ReadYearRange},
        {"year", &p.year, [](const Match& m) { return std::optional<std::string>(Year(Int(m.Group(1)))); }},
        // Numbers.
        {"number", &p.number, ReadNumber},
    };
}

std::string FirstPart(const std::string& language) {
    std::string out = language.substr(0, language.find('-'));
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

Lexicon LexiconFor(const std::vector<LexiconEntry>& entries, const std::string& language) {
    Lexicon out;
    std::vector<std::string> words;
    for (const LexiconEntry& entry : entries) {
        if (FirstPart(entry.language.empty() ? "en" : entry.language) != language || entry.word.empty()) {
            continue;
        }
        std::string say;
        if (!entry.say.empty()) {
            say = entry.say;
        } else if (!entry.phonemes.empty()) {
            say = "[" + entry.word + "](/" + entry.phonemes + "/)";
        } else {
            continue;
        }
        if (out.say.count(entry.word) == 0) {
            words.push_back(entry.word);
        }
        out.say[entry.word] = say;
    }
    if (words.empty()) {
        return out;
    }
    std::stable_sort(words.begin(), words.end(), [](const std::string& a, const std::string& b) {
        return Length(a) > Length(b);
    });
    std::vector<std::string> escaped;
    for (const std::string& word : words) {
        escaped.push_back(Escape(word));
    }
    // Not inside a phoneme link it already wrote: [word](/.../). A handle's body is not a word of
    // its own: "@name" is matched by an entry for the whole handle, and an entry for "name"
    // applies once the handle filter has made it a word.
    out.pattern = std::make_unique<Regex>(R"re((?<![\w'\[@])()re" + Join(escaped, "|") + R"re()(?![\w\]]))re");
    return out;
}

/// `pattern`'s matches replaced, with a span for each. A match that overlaps a protected range
/// (text a lexicon entry wrote) is left alone.
std::pair<std::string, std::vector<TextSpan>> Substitute(
    const Regex& pattern, const std::string& text, const Replace& replace,
    const std::vector<std::pair<std::size_t, std::size_t>>& protected_ranges) {
    std::string out;
    std::vector<TextSpan> spans;
    std::size_t last = 0;
    for (const Match& match : pattern.FindAll(text)) {
        const bool guarded = std::any_of(protected_ranges.begin(), protected_ranges.end(), [&](const auto& range) {
            return match.Begin() < range.second && range.first < match.End();
        });
        if (guarded) {
            continue;
        }
        const std::optional<std::string> made = replace(match);
        if (!made || *made == match.Group()) {
            continue;
        }
        out.append(text, last, match.Begin() - last);
        spans.push_back(TextSpan{match.Begin(), match.End(), out.size(), out.size() + made->size()});
        out += *made;
        last = match.End();
    }
    out.append(text, last, std::string::npos);
    return {std::move(out), std::move(spans)};
}

/// An offset in a step's output as an offset in its input.
std::size_t Back(const TextStep& step, std::size_t pos, bool is_end) {
    std::ptrdiff_t delta = 0;
    for (const TextSpan& span : step.spans) {
        if (pos <= span.out_begin) {
            break;
        }
        if (pos < span.out_end) {
            return is_end ? span.in_end : span.in_begin;
        }
        delta += static_cast<std::ptrdiff_t>(span.in_end - span.in_begin) -
                 static_cast<std::ptrdiff_t>(span.out_end - span.out_begin);
    }
    return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(pos) + delta);
}

/// Byte offset -> code point offset, for every byte offset of `text` (and its end).
std::vector<std::size_t> CodePoints(const std::string& text) {
    std::vector<std::size_t> out(text.size() + 1, 0);
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = count;
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            // A lead byte: the offsets inside its character count as its start.
            ++count;
        } else {
            out[i] = count - 1;
        }
    }
    out[text.size()] = count;
    return out;
}


std::vector<std::string> FindHandles(const std::string& text) {
    std::vector<std::string> out;
    for (const Match& match : P().handle.FindAll(text)) {
        out.push_back(match.Group());
    }
    return out;
}

}  // namespace filter_internal

std::string HandleReading(std::string_view handle, const std::string& words_dir) {
    return filter_internal::ReadHandle(std::string(handle), words_dir);
}

std::vector<std::string> Handles(std::string_view text) {
    return filter_internal::FindHandles(std::string(text));
}

std::string NumberInWords(std::uint64_t n) { return filter_internal::Words(n); }
std::string OrdinalInWords(std::uint64_t n) { return filter_internal::Ordinal(n); }
std::string YearInWords(std::uint64_t n) { return filter_internal::Year(n); }

}  // namespace tts
