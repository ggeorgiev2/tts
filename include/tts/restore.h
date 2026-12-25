// Caption / timed-text restoration: undo a filter pipeline on word cues, and the
// canonical form in which cues and text are compared.
#ifndef TTS_RESTORE_H_
#define TTS_RESTORE_H_

#include "tts/filter.h"
#include "tts/filter_pipeline.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace tts {

/// One timed cue: start and end in seconds, and the cue text.
struct TimedTextCue {
    double begin = 0;
    double end = 0;
    std::string text;
};

using TimedTextCues = std::vector<TimedTextCue>;

/// `s` with curly apostrophes (U+2018, U+2019) replaced by ASCII `'`.
std::string NormalizeUtf8PunctuationForRestoreCompare(std::string_view s);

struct RestoreOutputNormalization {
    std::string normalized;
    /// old_byte_to_new_byte[i] is the index in `normalized` that original byte i maps to.
    /// Size is s.size() + 1.
    std::vector<std::size_t> old_byte_to_new_byte;
};

/// Scan output whose layout matches joined cue text after dash-spacing and curly-apostrophe
/// canonicalization.
RestoreOutputNormalization NormalizeOutputForRestoreScan(std::string_view s);

/// Canonical form used to compare joined cues with a filter step: curly apostrophes, dash
/// spacing, ASCII case, and whitespace.
std::string CanonicalRestoreText(std::string_view s);

/// Join cues the way restore scans them: spaces between words, none around dashes, hyphens,
/// paragraph breaks, or standalone punctuation.
std::string JoinTimedTextCues(const TimedTextCues& cues);

/// Undo filter history on cues: one inverse step per history entry, last filter first.
/// Throws std::runtime_error when joined cues cannot be aligned with a step.
void RestoreTimedTextCues(const std::vector<TextStep>& steps, TimedTextCues* cues);
void RestoreTimedTextCues(const std::vector<TextFilterApplyResult>& steps, TimedTextCues* cues);

/// Apply pipeline steps forward onto cues (preimage → postimage) by inverting each step and
/// restoring in reverse filter order.
void ApplyFilterStepsForwardToTimedTextCues(const std::vector<TextStep>& steps, TimedTextCues* cues);

}  // namespace tts

#endif  // TTS_RESTORE_H_
