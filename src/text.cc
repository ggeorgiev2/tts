// ToSpeechText: the public entry that runs the filter pipeline once.
#include "tts/text.h"

#include "filter/engine.h"
#include "mark_tags.h"
#include "voice_tags.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace tts {
namespace {

class LexiconFilter : public TextFilter {
   public:
    explicit LexiconFilter(filter_internal::Lexicon lexicon) : lexicon_(std::move(lexicon)) {}

    std::string Name() const override { return "lexicon"; }

    std::optional<TextFilterApplyResult> Apply(std::string_view in, const TextFilterContext& context) const override {
        if (!lexicon_.pattern) {
            return std::nullopt;
        }
        const std::string input(in);
        auto [output, spans] = filter_internal::Substitute(
            *lexicon_.pattern, input,
            [this](const filter_internal::Match& m) { return std::optional<std::string>(lexicon_.say.at(m.Group(1))); },
            context.protected_ranges);
        if (spans.empty()) {
            return std::nullopt;
        }
        return TextFilterApplyResult{input, std::move(output), std::move(spans)};
    }

   private:
    filter_internal::Lexicon lexicon_;
};

TextStep ApplySay(const std::string& current, const std::vector<Replacement>& say) {
    std::vector<Replacement> ordered = say;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const Replacement& a, const Replacement& b) { return a.pos < b.pos; });
    TextStep step;
    step.name = "explain";
    step.input = current;
    std::size_t last = 0;
    for (const Replacement& entry : ordered) {
        const std::size_t begin = entry.pos;
        const std::size_t end = entry.pos + entry.len;
        if (begin < last || end > current.size()) {
            throw std::runtime_error("tts: a say entry at " + std::to_string(begin) +
                                     " overlaps another or leaves the text");
        }
        step.output.append(current, last, begin - last);
        step.spans.push_back(TextSpan{begin, end, step.output.size(), step.output.size() + entry.with.size()});
        step.output += entry.with;
        last = end;
    }
    step.output.append(current, last, std::string::npos);
    return step;
}

void ShiftProtected(std::vector<std::pair<std::size_t, std::size_t>>* ranges, const std::vector<TextSpan>& spans) {
    for (auto& range : *ranges) {
        std::ptrdiff_t shift = 0;
        for (const TextSpan& span : spans) {
            if (span.in_end <= range.first) {
                shift += static_cast<std::ptrdiff_t>(span.out_end - span.out_begin) -
                         static_cast<std::ptrdiff_t>(span.in_end - span.in_begin);
            }
        }
        range.first = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(range.first) + shift);
        range.second = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(range.second) + shift);
    }
}

}  // namespace

const std::vector<LexiconEntry>& DefaultLexicon() {
    static const std::vector<LexiconEntry> entries = {
        // Mary Phagan: FAY-gan, not FAG-an.
        {"Phagan", "Faygan", "", "en"},
        // Pinyin Zhao, as in Changpeng Zhao: JOW (zh is near an English j); the engine read ZHOW.
        {"Zhao", "", "ʤˈW", "en"},
        // Xinhua, China's state news agency: shin-HWAH; the engine read ZIN-hyoo-uh.
        {"Xinhua", "", "ʃˌɪnhwˈɑ", "en"},
        // Sidney Paget, the illustrator: PAJ-it.
        {"Paget", "Pajet", "", "en"},
        // Poe's old spelling of frenzy.
        {"phrenzy", "frenzy", "", "en"},
        // Dario Amodei: ah-moh-DAY; the engine read AM-oh-dee.
        {"Amodei", "", "ˌɑmOdˈA", "en"},
        // Cenk Uygur: JENK, the Turkish c is an English j, as he says it; the engine read SENK, heard as 'Thank'.
        {"Cenk", "", "ʤˈɛŋk", "en"},
        // Cenk Uygur: YOO-gur, as he says it; the engine read EYE-gur.
        {"Uygur", "", "jˈuɡəɹ", "en"},
        // The magazine UnHerd: said as unheard.
        {"UnHerd", "", "ʌnhˈɜɹd", "en"},
        // Tom Ough: OH, rhymes with go. His own voice, 'I'm Tom O', Anglofuturism ep. 001 at 0:27; Nick Hilton introduces 'Tom O', Ned Ludd Radio Hour, 'A Brief History of the Ends of the World', 2:49.
        {"Ough", "", "ˈO", "en"},
        // The Department of Commerce in a lobbying filing, said letter by letter; the engine read 'dock' (phonemes dˈɑk).
        {"DOC", "D O C", "", "en"},
        // The Department of Defense, said letter by letter; the engine read 'dod' (phonemes dˈɑd).
        {"DOD", "D O D", "", "en"},
        // Scott Bessent: BESS-uhnt, stressed on the first syllable like crescent and peasant; the engine read bess-ENT (bɛsˈɛnt).
        {"Bessent", "", "bˈɛsᵊnt", "en"},
        // Johny Srouji: SROO-jee; the engine spelled out the S (ˈɛsɹˈWʤi).
        {"Srouji", "", "sɹˈuʤi", "en"},
        // Jen-Hsun Huang, Jensen Huang's given name in Wade-Giles: JEN-shun; the engine read the hs as 'aitch s'.
        {"Jen-Hsun", "Jen Shun", "", "en"},
        // The company Uber: OO-ber; the engine read YOO-ber.
        {"Uber", "", "ˈubəɹ", "en"},
        // The Israeli news site Ynet: WHY-net; the engine read 'unit'.
        {"Ynet", "Why Net", "", "en"},
        // Ynet's English edition: WHY-net news; the engine read 'unit news'.
        {"Ynetnews", "Why Net News", "", "en"},
        // Condé Nast, written without the accent: con-DAY; the engine read CON-dee.
        {"Conde", "", "kɑndˈA", "en"},
        // Todd Blanche, as he and the press say it: BLANCH; the engine read the French BLAHNSH.
        {"Blanche", "", "blˈænʧ", "en"},
        // The exchange Binance: BY-nance, as the company says it; the engine stressed the second syllable.
        {"Binance", "", "bˈInæns", "en"},
        // The title Ms.: MIZ; the engine spelled it out, M S.
        {"Ms", "", "mˈɪz", "en"},
        // The abbreviation Nov. in a date: November; the engine read 'nahv'.
        {"Nov", "November", "", "en"},
        // The abbreviation Dec. in a date: December; the engine read 'deck'.
        {"Dec", "December", "", "en"},
        // Natl in a lobbying filing's list of agencies (Natl Security Council): National; the engine read 'nattle'.
        {"Natl", "National", "", "en"},
        // Atty. in a title (California Atty. Gen.): Attorney; the engine read 'atty'.
        {"Atty", "Attorney", "", "en"},
        // A member's party and state (R-Fla.): R, Florida; the engine read 'ar-flah'.
        {"R-Fla", "R Florida", "", "en"},
        // A member's party and state (R-Mich.): R, Michigan; the engine read 'ar-mitch'.
        {"R-Mich", "R Michigan", "", "en"},
        // Los in Los Angeles: LAWSS; the engine read LOHZ, heard as Low's.
        {"Los", "", "lˈɔs", "en"},
        // Eyal Waldman, a Hebrew given name: eye-AHL; the engine read EYE-ul, heard as Iol.
        {"Eyal", "", "Iˈɑl", "en"},
        // Tobias Lütke: LOOT-kee, as he is introduced in English; the engine dropped the final syllable (lˈutk).
        {"Lütke", "", "lˈutki", "en"},
        // Wachtell, Lipton, Rosen & Katz: WOCK-tell; the engine read WATCH-tell, heard as Watchtower.
        {"Wachtell", "", "wˈɑktɛl", "en"},
        // Nacionale News: nah-see-oh-NAH-lay, read as the Spanish-style spelling it is; the engine read NASH-un-ale.
        {"Nacionale", "", "nˌɑsiOnˈɑlA", "en"},
        // Said the same either way; read as two words so the transcript check, which keeps a hyphenated word whole, can match the recognizer's '3rd Quarter' (tools/narration/stt_exceptions.yaml, third).
        {"third-quarter", "third quarter", "", "en"},
    };
    return entries;
}

std::pair<std::size_t, std::size_t> SpeechText::Source(std::size_t begin, std::size_t end) const {
    for (auto step = steps.rbegin(); step != steps.rend(); ++step) {
        begin = filter_internal::Back(*step, begin, false);
        end = filter_internal::Back(*step, end, true);
    }
    return {begin, end};
}

SpeechText ToSpeechText(std::string_view text, const SpeechTextOptions& options) {
    SpeechText result;
    result.text = std::string(text);
    std::string current = result.text;
    std::vector<std::pair<std::size_t, std::size_t>> protected_ranges;

    if (!options.say.empty()) {
        TextStep step = ApplySay(current, options.say);
        current = step.output;
        result.steps.push_back(std::move(step));
    }
    // A voice tag reaches the engine as written: no filter reads "0.95" in speed="0.95".
    for (const internal::VoiceTag& tag : internal::FindVoiceTags(current)) {
        protected_ranges.emplace_back(tag.begin, tag.end);
    }
    for (const internal::MarkTag& tag : internal::FindMarkTags(current)) {
        protected_ranges.emplace_back(tag.begin, tag.end);
    }

    const std::string language = filter_internal::FirstPart(options.language.empty() ? "en" : options.language);
    TextFilterFactoryOptions factory;
    factory.language = options.language;
    factory.words_dir = options.words_dir;
    factory.default_pronunciation = options.default_pronunciation;
    factory.pronunciation = options.pronunciation;
    factory.spell_surface_numbers = options.spell_surface_numbers;
    std::vector<TextFilterPtr> filters;
    // The caller's lexicon runs first, as before.
    filter_internal::Lexicon lexicon = filter_internal::LexiconFor(options.lexicon, language);
    if (lexicon.pattern) {
        filters.push_back(std::make_shared<LexiconFilter>(std::move(lexicon)));
    }
    std::vector<TextFilterPtr> rest = DefaultTextFilters(factory);
    filters.insert(filters.end(), rest.begin(), rest.end());
    // The built-in English lexicon runs after the English filters, so a filter that already reads
    // a word in context keeps it ("Dec. 1" is "December first", "(R-Fla.)" is "Republican of
    // Florida"), and it reads the words those filters leave ("The Dec. issue"). A caller's entry
    // has already rewritten its word, so the caller's reading wins.
    if (language == "en") {
        std::vector<LexiconEntry> builtin;
        for (const LexiconEntry& entry : DefaultLexicon()) {
            const bool overridden = std::any_of(
                options.lexicon.begin(), options.lexicon.end(), [&](const LexiconEntry& caller) {
                    return caller.word == entry.word &&
                           filter_internal::FirstPart(caller.language.empty() ? "en" : caller.language) == "en";
                });
            if (!overridden) {
                builtin.push_back(entry);
            }
        }
        filter_internal::Lexicon built = filter_internal::LexiconFor(builtin, language);
        if (built.pattern) {
            filters.push_back(std::make_shared<LexiconFilter>(std::move(built)));
        }
    }

    for (int round = 0; round < kMaxTextFilterRounds; ++round) {
        bool changed = false;
        TextFilterContext context;
        context.protected_ranges = protected_ranges;
        for (const TextFilterPtr& filter : filters) {
            context.protected_ranges = protected_ranges;
            std::optional<TextFilterApplyResult> applied = filter->Apply(current, context);
            if (!applied) {
                continue;
            }
            ShiftProtected(&protected_ranges, applied->replacements);
            if (filter->Name() == "lexicon") {
                for (const TextSpan& span : applied->replacements) {
                    protected_ranges.emplace_back(span.out_begin, span.out_end);
                }
            }
            result.steps.push_back(TextStep{filter->Name(), current, applied->output, applied->replacements});
            current = std::move(applied->output);
            changed = true;
        }
        if (!changed) {
            result.spoken = std::move(current);
            return result;
        }
    }
    throw std::runtime_error("tts: the text did not settle in " + std::to_string(kMaxTextFilterRounds) +
                             " rounds of filters: " + result.text.substr(0, 80));
}

std::vector<std::string> TextFilters(std::string_view language) {
    std::vector<std::string> out = {"lexicon"};
    if (filter_internal::FirstPart(std::string(language.empty() ? "en" : language)) == "en") {
        for (const filter_internal::Filter& filter : filter_internal::EnglishFilters("")) {
            if (out.back() != filter.name) {
                out.push_back(filter.name);
            }
        }
    }
    return out;
}

std::string ToJson(const SpeechText& speech_text) {
    nlohmann::ordered_json out;
    out["spoken"] = speech_text.spoken;
    out["steps"] = nlohmann::ordered_json::array();
    for (const TextStep& step : speech_text.steps) {
        const std::vector<std::size_t> in = filter_internal::CodePoints(step.input);
        const std::vector<std::size_t> made = filter_internal::CodePoints(step.output);
        nlohmann::ordered_json spans = nlohmann::ordered_json::array();
        for (const TextSpan& span : step.spans) {
            spans.push_back({in[span.in_begin], in[span.in_end], made[span.out_begin], made[span.out_end]});
        }
        out["steps"].push_back({{"name", step.name}, {"input", step.input}, {"output", step.output}, {"spans", spans}});
    }
    if (speech_text.steps.empty()) {
        out["mapping"] = nullptr;
    } else {
        const std::vector<std::size_t> source = filter_internal::CodePoints(speech_text.text);
        nlohmann::ordered_json mapping = nlohmann::ordered_json::array();
        const std::string& spoken = speech_text.spoken;
        for (std::size_t at = 0; at <= spoken.size(); ++at) {
            if (at < spoken.size() && (static_cast<unsigned char>(spoken[at]) & 0xC0) == 0x80) {
                continue;
            }
            const auto [begin, end] = speech_text.Source(at, at);
            mapping.push_back({source[begin], source[end]});
        }
        out["mapping"] = std::move(mapping);
    }
    return out.dump();
}

}  // namespace tts
