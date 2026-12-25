// The default filter list, the one that spells everything out, and constructors for each named filter.
#ifndef TTS_FILTER_FACTORY_H_
#define TTS_FILTER_FACTORY_H_

#include "tts/filter.h"

#include <string>
#include <vector>

namespace tts {

/// One whole-word pronunciation rewrite. `word` is matched as a whole word; `say` is what the
/// engine reads. Restoration maps `say` back to `word`.
struct PronunciationRule {
    std::string word;
    std::string say;
};

/// The built-in rules: BAS→Bass, produced→produce, Korra→Cora, Korra's→Cora's.
std::vector<PronunciationRule> DefaultPronunciationRules();

struct TextFilterFactoryOptions {
    /// "en", "en-us", "en-gb": the English filters. Any other language gets the lexicon only
    /// when one is supplied through MakeLexiconFilter.
    std::string language = "en";
    /// Folder with unigrams.txt, bigrams.txt and words.txt, for handles and web addresses.
    std::string words_dir;
    /// When true, DefaultTextFilters includes the built-in pronunciation rules (and any extra
    /// rules in `pronunciation`). Off by default so ToSpeechText keeps tts's current output.
    bool default_pronunciation = false;
    /// Extra or override rules. A rule whose `word` matches a default replaces that default.
    std::vector<PronunciationRule> pronunciation;
    /// When true, spell decimals, single percentages and dollar amounts. Off by
    /// default: tts leaves those to the engine.
    bool spell_surface_numbers = false;
};

/// The English (or lexicon-only) pipeline ToSpeechText runs. Pronunciation and surface-number
/// spelling are included only when the options ask for them.
std::vector<TextFilterPtr> DefaultTextFilters(const TextFilterFactoryOptions& options = {});

/// DefaultTextFilters with everything spelled out: the built-in pronunciation rules on, and
/// decimals, single percentages and dollar amounts in words, whatever the options say of those two.
std::vector<TextFilterPtr> SpokenTextFilters(const TextFilterFactoryOptions& options = {});

TextFilterPtr MakePronunciationFilter(std::vector<PronunciationRule> rules);
TextFilterPtr MakeBibleVerseFilter();
TextFilterPtr MakeHourlyRateFilter();
TextFilterPtr MakeScaledSuffixFilter();
TextFilterPtr MakeTildeAboutFilter();
TextFilterPtr MakeCalendarYearFilter();
TextFilterPtr MakeSpokenNumbersFilter();
TextFilterPtr MakeSurfaceNumbersFilter();

}  // namespace tts

#endif  // TTS_FILTER_FACTORY_H_
