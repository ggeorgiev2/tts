// Optional spelling of decimals, single percentages and dollar amounts, with "and" after
// hundreds. Off in the default ToSpeechText pipeline.
#include "tts/filter_factory.h"

#include "filter/regex.h"
#include "filter/words.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tts {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

std::string DigitWords(char c) {
    static const char* k[] = {"zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
    return k[c - '0'];
}

std::string SpellDecimal(const std::string& whole, const std::string& frac) {
    const auto n = filter_internal::Number(whole);
    if (!n) {
        return whole + "." + frac;
    }
    std::string out = filter_internal::Words(*n) + " point";
    for (char c : frac) {
        if (!IsDigit(c)) {
            break;
        }
        out += " " + DigitWords(c);
    }
    return out;
}

struct Edit {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::string made;
};

void Collect(const std::string& input, const filter_internal::Regex& pattern, const TextFilterContext& context,
             std::string (*spell)(const filter_internal::Match&), std::vector<Edit>* edits) {
    for (const filter_internal::Match& match : pattern.FindAll(input)) {
        const bool guarded =
            std::any_of(context.protected_ranges.begin(), context.protected_ranges.end(), [&](const auto& range) {
                return match.Begin() < range.second && range.first < match.End();
            });
        if (guarded) {
            continue;
        }
        const bool overlap = std::any_of(edits->begin(), edits->end(), [&](const Edit& edit) {
            return match.Begin() < edit.end && edit.begin < match.End();
        });
        if (overlap) {
            continue;
        }
        const std::string made = spell(match);
        if (made == match.Group()) {
            continue;
        }
        edits->push_back(Edit{match.Begin(), match.End(), made});
    }
}

std::string SpellDecimalPercent(const filter_internal::Match& m) {
    return SpellDecimal(m.Group(1), m.Group(2)) + " percent";
}
std::string SpellIntegerPercent(const filter_internal::Match& m) {
    const auto n = filter_internal::Number(m.Group(1));
    return n ? filter_internal::Words(*n) + " percent" : m.Group();
}
std::string SpellPlainDecimal(const filter_internal::Match& m) { return SpellDecimal(m.Group(1), m.Group(2)); }
std::string SpellDollars(const filter_internal::Match& m) {
    const auto n = filter_internal::Number(m.Group(1));
    return n ? "$" + filter_internal::Words(*n) : m.Group();
}

class SurfaceNumbersFilter : public TextFilter {
   public:
    SurfaceNumbersFilter()
        : decimal_percent_(R"re((?<![\w./])(\d{1,3}(?:,\d{3})*|\d+)\.(\d+)\s*%)re"),
          integer_percent_(R"re((?<![\w./])(\d{1,3}(?:,\d{3})*|\d+)\s*%)re"),
          decimal_(R"re((?<![\w./$])(\d{1,3}(?:,\d{3})*|\d+)\.(\d+)(?![\w./]))re"),
          dollars_(R"re(\$(\d{1,3}(?:,\d{3})+|\d+)(?!\.\d)(?![\w]))re") {}

    std::string Name() const override { return "surface number"; }

    std::optional<TextFilterApplyResult> Apply(std::string_view in, const TextFilterContext& context) const override {
        const std::string input(in);
        std::vector<Edit> edits;
        Collect(input, decimal_percent_, context, SpellDecimalPercent, &edits);
        Collect(input, integer_percent_, context, SpellIntegerPercent, &edits);
        Collect(input, decimal_, context, SpellPlainDecimal, &edits);
        Collect(input, dollars_, context, SpellDollars, &edits);
        if (edits.empty()) {
            return std::nullopt;
        }
        std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.begin < b.begin; });
        std::string out;
        std::vector<TextSpan> spans;
        std::size_t last = 0;
        for (const Edit& edit : edits) {
            if (edit.begin < last) {
                continue;
            }
            out.append(input, last, edit.begin - last);
            spans.push_back(TextSpan{edit.begin, edit.end, out.size(), out.size() + edit.made.size()});
            out += edit.made;
            last = edit.end;
        }
        out.append(input, last, std::string::npos);
        return TextFilterApplyResult{input, std::move(out), std::move(spans)};
    }

   private:
    filter_internal::Regex decimal_percent_;
    filter_internal::Regex integer_percent_;
    filter_internal::Regex decimal_;
    filter_internal::Regex dollars_;
};

}  // namespace

TextFilterPtr MakeSurfaceNumbersFilter() { return std::make_shared<SurfaceNumbersFilter>(); }

}  // namespace tts
