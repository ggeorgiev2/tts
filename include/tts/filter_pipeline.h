// Fixed-point pipeline, span helpers, and history JSON for tts text filters.
#ifndef TTS_FILTER_PIPELINE_H_
#define TTS_FILTER_PIPELINE_H_

#include "tts/filter.h"

#include <string>
#include <string_view>
#include <vector>

namespace tts {

inline constexpr int kMaxTextFilterRounds = 10;

/// Longest common prefix + longest common suffix → one substitution span for the differing
/// middle. Used when a filter rewrites the whole string rather than recording each match.
std::vector<TextSpan> CompactDiffToSpans(const std::string& in, const std::string& out);

/// When a number replacement immediately follows `$` in both input and output, widen spans so
/// cues like `$50,000` participate in restore.
void ExtendLeadingDollarSign(const std::string& input, const std::string& output, std::vector<TextSpan>* spans);

/// Swap each span so restore can run a step forward (preimage → postimage).
TextFilterApplyResult InvertFilterStep(const TextFilterApplyResult& step);

struct FixedPointRunResult {
    std::string final_text;
    /// Every non-noop Apply in fixed-point order (multiple rounds). Unchanged applies are omitted.
    std::vector<TextStep> steps;
};

/// Runs filters in registration order each round until a full round makes no change, or
/// kMaxTextFilterRounds is exceeded. Throws std::runtime_error on a null filter, a mismatched
/// input snapshot, or non-convergence.
FixedPointRunResult RunFixedPoint(const std::vector<TextFilterPtr>& filters, std::string_view pipeline_input);

/// History JSON: {"original_input", "version": 2, "steps": [{"name", "input", "output",
/// "replacements": [{"in_begin", "in_end", "out_begin", "out_end"}]}]}. Byte offsets.
std::string HistoryToJson(std::string_view original_input, const std::vector<TextStep>& steps);
std::vector<TextStep> HistoryFromJson(std::string_view json);

}  // namespace tts

#endif  // TTS_FILTER_PIPELINE_H_
