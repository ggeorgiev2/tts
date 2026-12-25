#include "tts/filter_factory.h"

#include "filter/engine.h"
#include "tts/filter_pipeline.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tts {
namespace {

class RegexReplaceFilter : public TextFilter {
   public:
    RegexReplaceFilter(std::string name, const filter_internal::Regex* pattern, filter_internal::Replace replace)
        : name_(std::move(name)), pattern_(pattern), replace_(std::move(replace)) {}

    std::string Name() const override { return name_; }

    std::optional<TextFilterApplyResult> Apply(std::string_view in, const TextFilterContext& context) const override {
        const std::string input(in);
        auto [output, spans] = filter_internal::Substitute(*pattern_, input, replace_, context.protected_ranges);
        if (spans.empty()) {
            return std::nullopt;
        }
        return TextFilterApplyResult{input, std::move(output), std::move(spans)};
    }

   private:
    std::string name_;
    const filter_internal::Regex* pattern_;
    filter_internal::Replace replace_;
};

class CompositeFilter : public TextFilter {
   public:
    CompositeFilter(std::string name, std::vector<TextFilterPtr> parts)
        : name_(std::move(name)), parts_(std::move(parts)) {}

    std::string Name() const override { return name_; }

    std::optional<TextFilterApplyResult> Apply(std::string_view in, const TextFilterContext& context) const override {
        const std::string input(in);
        std::string current = input;
        bool changed = false;
        for (const TextFilterPtr& part : parts_) {
            std::optional<TextFilterApplyResult> applied = part->Apply(current, context);
            if (!applied) {
                continue;
            }
            current = applied->output;
            changed = true;
        }
        if (!changed) {
            return std::nullopt;
        }
        TextFilterApplyResult result;
        result.input = input;
        result.output = current;
        result.replacements = CompactDiffToSpans(input, current);
        return result;
    }

   private:
    std::string name_;
    std::vector<TextFilterPtr> parts_;
};

std::vector<PronunciationRule> MergePronunciation(const TextFilterFactoryOptions& options) {
    std::vector<PronunciationRule> rules;
    if (options.default_pronunciation) {
        rules = DefaultPronunciationRules();
    }
    for (const PronunciationRule& rule : options.pronunciation) {
        if (rule.word.empty()) {
            continue;
        }
        bool replaced = false;
        for (PronunciationRule& have : rules) {
            if (have.word == rule.word) {
                have.say = rule.say;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            rules.push_back(rule);
        }
    }
    return rules;
}

TextFilterPtr WrapNamed(const std::string& name, const std::string& words_dir) {
    std::vector<TextFilterPtr> parts;
    for (filter_internal::Filter& filter : filter_internal::EnglishFilters(words_dir)) {
        if (filter.name == name) {
            parts.push_back(std::make_shared<RegexReplaceFilter>(filter.name, filter.pattern, filter.replace));
        }
    }
    if (parts.size() == 1) {
        return parts.front();
    }
    return std::make_shared<CompositeFilter>(name, std::move(parts));
}

}  // namespace

std::vector<TextFilterPtr> DefaultTextFilters(const TextFilterFactoryOptions& options) {
    std::vector<TextFilterPtr> out;
    const std::string language = filter_internal::FirstPart(options.language.empty() ? "en" : options.language);
    const std::vector<PronunciationRule> pronunciation = MergePronunciation(options);
    if (!pronunciation.empty()) {
        out.push_back(MakePronunciationFilter(pronunciation));
    }
    if (language == "en") {
        for (filter_internal::Filter& filter : filter_internal::EnglishFilters(options.words_dir)) {
            out.push_back(std::make_shared<RegexReplaceFilter>(filter.name, filter.pattern, filter.replace));
        }
        if (options.spell_surface_numbers) {
            out.push_back(MakeSurfaceNumbersFilter());
        }
    }
    return out;
}

std::vector<TextFilterPtr> SpokenTextFilters(const TextFilterFactoryOptions& options) {
    TextFilterFactoryOptions spelled = options;
    spelled.default_pronunciation = true;
    spelled.spell_surface_numbers = true;
    if (spelled.language.empty()) {
        spelled.language = "en";
    }
    return DefaultTextFilters(spelled);
}

TextFilterPtr MakeBibleVerseFilter() { return WrapNamed("verse", ""); }
TextFilterPtr MakeHourlyRateFilter() { return WrapNamed("rate", ""); }
TextFilterPtr MakeScaledSuffixFilter() { return WrapNamed("scaled", ""); }
TextFilterPtr MakeTildeAboutFilter() { return WrapNamed("tilde", ""); }
TextFilterPtr MakeCalendarYearFilter() { return WrapNamed("year", ""); }
TextFilterPtr MakeSpokenNumbersFilter() { return WrapNamed("number", ""); }

}  // namespace tts
