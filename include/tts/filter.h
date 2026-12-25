// tts text filters: one UTF-8 transform, the spans it wrote, and the result of applying it.
//
// A filter is a named rewrite; a pipeline runs filters to a
// fixed point; restoration walks the recorded spans back onto timed cues. This header needs no
// speech engine and no model.
#ifndef TTS_FILTER_H_
#define TTS_FILTER_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tts {

/// One replacement: bytes [in_begin, in_end) of a step's input became [out_begin, out_end) of
/// its output.
struct TextSpan {
    std::size_t in_begin = 0;
    std::size_t in_end = 0;
    std::size_t out_begin = 0;
    std::size_t out_end = 0;
};

/// Result of applying one text filter: the input snapshot, the full output, and every edited
/// span. `replacements` is empty when `output` equals `input`.
struct TextFilterApplyResult {
    std::string input;
    std::string output;
    std::vector<TextSpan> replacements;
};

/// One filter's pass over the text: every replacement it made, in order. Same fields as
/// TextFilterApplyResult, plus the filter's name ("date", "year", "number", "lexicon", ...).
struct TextStep {
    std::string name;
    std::string input;
    std::string output;
    std::vector<TextSpan> spans;
};

/// Ranges of the current text that a later filter must leave alone (what a lexicon entry wrote).
struct TextFilterContext {
    std::vector<std::pair<std::size_t, std::size_t>> protected_ranges;
};

/// Pluggable UTF-8 text transform. Implementations are behavior-named (verse, year, number);
/// the regex or other mechanism stays private.
class TextFilter {
   public:
    virtual ~TextFilter() = default;

    /// Filter name recorded on each step ("verse", "year", "pronunciation", ...).
    virtual std::string Name() const = 0;

    /// Empty when this filter makes no change to `in`. Non-empty results are recorded in the
    /// pipeline history. `context` may name ranges the filter must not rewrite.
    virtual std::optional<TextFilterApplyResult> Apply(std::string_view in,
                                                       const TextFilterContext& context = {}) const = 0;
};

using TextFilterPtr = std::shared_ptr<TextFilter>;

/// Longer names for the same types, for a caller that prefers them.
using TtsTextReplacementSpan = TextSpan;
using TtsTextFilterApplyResult = TextFilterApplyResult;
using ITtsTextFilter = TextFilter;
using ITtsTextFilterPtr = TextFilterPtr;

}  // namespace tts

#endif  // TTS_FILTER_H_
