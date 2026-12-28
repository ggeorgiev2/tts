// tts text: the text on the page turned into the text a speech engine reads.
//
// An engine reads plain words well and notation badly: a date in figures, a Roman numeral, a
// web address, a handle, a docket number. The filters here rewrite notation into words and keep
// the span of every replacement, so a time on the spoken text maps back to the text on the page.
// One set of filters for every caller; what a caller adds is data: a lexicon of its own words.
//
// The composable pieces live in tts/filter.h, tts/filter_pipeline.h, tts/filter_factory.h and
// tts/restore.h. ToSpeechText runs DefaultTextFilters once; it does not filter twice.
//
// This header and its target (//:text) need no speech engine and no model.
#ifndef TTS_TEXT_H_
#define TTS_TEXT_H_

#include "tts/filter.h"
#include "tts/filter_factory.h"
#include "tts/filter_pipeline.h"
#include "tts/restore.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tts {

/// A caller's word and how to say it: `say` is a respelling ("Phelan" as "Faylan"); `phonemes`
/// are in the engine's alphabet and reach it as "[word](/phonemes/)". A whole word only. What an
/// entry writes is never changed by another filter.
struct LexiconEntry {
    std::string word;
    std::string say;
    std::string phonemes;
    /// The language the entry is for; its first part is compared ("en" serves "en-us").
    std::string language = "en";
};

/// A replacement the caller chose for one place in the text, applied before every filter and
/// then read by them like any text: bytes [pos, pos + len) become `with`.
struct Replacement {
    std::size_t pos = 0;
    std::size_t len = 0;
    std::string with;
};

struct SpeechTextOptions {
    /// "en", "en-us", "en-gb": the English filters run. Any other language gets the lexicon only.
    std::string language = "en";
    std::vector<LexiconEntry> lexicon;
    std::vector<Replacement> say;
    /// The folder with unigrams.txt, bigrams.txt and words.txt (word counts of a web corpus),
    /// for splitting a handle or a web address into words ("gardenlibrary" as "garden library").
    /// Needed only when the text has one; without it such a text is an error.
    std::string words_dir;
    /// Apply the built-in pronunciation rules (BAS→Bass, produced→produce, Korra→Cora).
    bool default_pronunciation = false;
    /// Extra or override pronunciation rules. Combined with the defaults when those are on.
    std::vector<PronunciationRule> pronunciation;
    /// Spell decimals, single percentages and dollar amounts. Off by default: the engine reads
    /// them.
    bool spell_surface_numbers = false;
};

struct SpeechText {
    std::string text;    // as given
    std::string spoken;  // what the engine reads
    /// Every step that changed the text, in order. Empty when `spoken` is `text`.
    std::vector<TextStep> steps;

    /// The bytes of `text` that bytes [begin, end) of `spoken` came from. A word inside a
    /// replacement maps to the whole replaced text: each word of "nineteen twelve" is "1912".
    std::pair<std::size_t, std::size_t> Source(std::size_t begin, std::size_t end) const;
};

/// The built-in English pronunciation lexicon: whole words the engine reads wrongly, each with a
/// respelling or phonemes. ToSpeechText applies it by default when the language is English. A
/// caller's `lexicon` entry for the same word and language takes its place.
const std::vector<LexiconEntry>& DefaultLexicon();

/// Runs the filters until none changes the text. Throws std::runtime_error when the text does
/// not settle, a `say` entry overlaps another or leaves the text, or the word counts are needed
/// and missing.
SpeechText ToSpeechText(std::string_view text, const SpeechTextOptions& options = {});

/// How a social-media handle is read: "@MapleGate042" as "at Maple Gate 042".
std::string HandleReading(std::string_view handle, const std::string& words_dir);

/// The handles in a text, as written ("@MapleGate042"), in order.
std::vector<std::string> Handles(std::string_view text);

/// Numbers in words, as the filters write them: 105 is "one hundred and five", the ordinal of
/// 21 "twenty-first", the year 1905 "nineteen oh five".
std::string NumberInWords(std::uint64_t n);
std::string OrdinalInWords(std::uint64_t n);
std::string YearInWords(std::uint64_t n);

/// The names of the filters for a language, in the order they run.
std::vector<std::string> TextFilters(std::string_view language = "en");

/// {"spoken", "steps": [{"name", "input", "output", "spans": [[in_begin, in_end, out_begin,
/// out_end]]}], "mapping"}. Positions in JSON count code points, not bytes. "mapping" has, for
/// each position of `spoken` (one more than its code points), the [begin, end] of `text` it came
/// from; null when no filter changed the text.
std::string ToJson(const SpeechText& speech_text);

}  // namespace tts

#endif  // TTS_TEXT_H_
