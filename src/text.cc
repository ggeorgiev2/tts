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
    filter_internal::Lexicon lexicon = filter_internal::LexiconFor(options.lexicon, language);
    if (lexicon.pattern) {
        filters.push_back(std::make_shared<LexiconFilter>(std::move(lexicon)));
    }
    std::vector<TextFilterPtr> rest = DefaultTextFilters(factory);
    filters.insert(filters.end(), rest.begin(), rest.end());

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
