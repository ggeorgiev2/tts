#include "tts/filter_factory.h"

#include "filter/regex.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tts {
namespace {

class PronunciationFilter : public TextFilter {
   public:
    explicit PronunciationFilter(std::vector<PronunciationRule> rules) : rules_(std::move(rules)) {
        std::stable_sort(rules_.begin(), rules_.end(), [](const PronunciationRule& a, const PronunciationRule& b) {
            return a.word.size() > b.word.size();
        });
        std::vector<std::string> escaped;
        for (const PronunciationRule& rule : rules_) {
            if (rule.word.empty() || rule.say.empty() || say_.count(rule.word) != 0) {
                continue;
            }
            say_[rule.word] = rule.say;
            escaped.push_back(filter_internal::Escape(rule.word));
        }
        if (!escaped.empty()) {
            pattern_ = std::make_unique<filter_internal::Regex>(R"re(\b()re" + filter_internal::Join(escaped, "|") +
                                                              R"re()\b)re");
        }
    }

    std::string Name() const override { return "pronunciation"; }

    std::optional<TextFilterApplyResult> Apply(std::string_view in, const TextFilterContext& context) const override {
        if (!pattern_) {
            return std::nullopt;
        }
        const std::string input(in);
        std::string out;
        std::vector<TextSpan> spans;
        std::size_t last = 0;
        for (const filter_internal::Match& match : pattern_->FindAll(input)) {
            const bool guarded =
                std::any_of(context.protected_ranges.begin(), context.protected_ranges.end(), [&](const auto& range) {
                    return match.Begin() < range.second && range.first < match.End();
                });
            if (guarded) {
                continue;
            }
            const std::string word = match.Group(1);
            const auto found = say_.find(word);
            if (found == say_.end() || found->second == word) {
                continue;
            }
            out.append(input, last, match.Begin() - last);
            spans.push_back(TextSpan{match.Begin(), match.End(), out.size(), out.size() + found->second.size()});
            out += found->second;
            last = match.End();
        }
        if (spans.empty()) {
            return std::nullopt;
        }
        out.append(input, last, std::string::npos);
        return TextFilterApplyResult{input, std::move(out), std::move(spans)};
    }

   private:
    std::vector<PronunciationRule> rules_;
    std::unordered_map<std::string, std::string> say_;
    std::unique_ptr<filter_internal::Regex> pattern_;
};

}  // namespace

std::vector<PronunciationRule> DefaultPronunciationRules() {
    return {
        {"BAS", "Bass"},
        {"produced", "produce"},
        {"Korra's", "Cora's"},
        {"Korra", "Cora"},
    };
}

TextFilterPtr MakePronunciationFilter(std::vector<PronunciationRule> rules) {
    return std::make_shared<PronunciationFilter>(std::move(rules));
}

}  // namespace tts
