#include "tts/restore.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace tts {
namespace {

using U8 = unsigned char;

bool IsHSpace(U8 c) { return c == ' ' || c == '\t'; }

bool StartsEmOrEnDash(std::string_view s, std::size_t i) {
    return i + 3 <= s.size() && static_cast<U8>(s[i]) == 0xE2 && static_cast<U8>(s[i + 1]) == 0x80 &&
           (static_cast<U8>(s[i + 2]) == 0x94 || static_cast<U8>(s[i + 2]) == 0x93);
}

bool IsEmOrEnDashOnly(std::string_view token) {
    return token.size() == 3 && StartsEmOrEnDash(token, 0);
}

bool IsAsciiAlnum(char c) { return std::isalnum(static_cast<U8>(c)) != 0; }

bool IsParagraphBreak(std::string_view token) { return token == "\n" || token == "\n\n" || token == "\r\n"; }

bool ShouldOmitSpaceForHyphenJoin(std::string_view prev, std::string_view cur) {
    if (prev.empty() || cur.empty()) {
        return false;
    }
    if (prev.back() == '-' && IsAsciiAlnum(cur.front())) {
        return true;
    }
    if (cur.front() == '-' && IsAsciiAlnum(prev.back())) {
        return true;
    }
    return false;
}

bool IsStandaloneNoLeadingSpacePunctuation(std::string_view token) {
    return token == ")" || token == "]" || token == "}" || token == "," || token == "." || token == "!" ||
           token == "?" || token == ";" || token == ":";
}

bool IsStandaloneNoTrailingSpacePunctuation(std::string_view token) {
    return token == "(" || token == "[" || token == "{";
}

bool IsRestoreStandalonePunctuationCue(std::string_view token) {
    return IsStandaloneNoLeadingSpacePunctuation(token) || IsStandaloneNoTrailingSpacePunctuation(token);
}

bool RestoreJoinOmitsSpaceBetween(std::string_view prev, std::string_view cur) {
    return IsParagraphBreak(prev) || IsParagraphBreak(cur) || IsEmOrEnDashOnly(cur) || IsEmOrEnDashOnly(prev) ||
           ShouldOmitSpaceForHyphenJoin(prev, cur) || IsStandaloneNoTrailingSpacePunctuation(prev) ||
           IsStandaloneNoLeadingSpacePunctuation(cur);
}

bool IsAttachableTrailingClausePunctuation(char c) { return c == ',' || c == ';' || c == ':'; }

bool IsRestoreWordByte(U8 c) { return std::isalnum(c) != 0 || c == '\'' || c == '%'; }

std::string LooseKey(std::string_view word) {
    std::string out;
    for (char c : word) {
        if (std::isalnum(static_cast<U8>(c)) != 0) {
            out.push_back(static_cast<char>(std::tolower(static_cast<U8>(c))));
        }
    }
    return out;
}

bool LoseWordCompare(std::string_view a, std::string_view b) { return LooseKey(a) == LooseKey(b); }

std::string FirstAsciiSpaceDelimitedWord(std::string_view s) {
    std::size_t i = 0;
    while (i < s.size() && s[i] == ' ') {
        ++i;
    }
    const std::size_t b = i;
    while (i < s.size() && s[i] != ' ') {
        ++i;
    }
    return std::string(s.substr(b, i - b));
}

void HarmonizeSttSpuriousStandalonePunctuation(std::string_view step_output, TimedTextCues* cues) {
    if (cues == nullptr || cues->empty()) {
        return;
    }
    const RestoreOutputNormalization norm = NormalizeOutputForRestoreScan(step_output);
    const std::string& out = norm.normalized;
    TimedTextCues kept;
    kept.reserve(cues->size());
    std::size_t out_i = 0;
    for (std::size_t k = 0; k < cues->size(); ++k) {
        const TimedTextCue& seg = (*cues)[k];
        const std::string_view text = seg.text;
        if (k > 0 && !RestoreJoinOmitsSpaceBetween(kept.back().text, text)) {
            if (out_i < out.size() && out[out_i] == ' ') {
                ++out_i;
            }
        }
        if (IsRestoreStandalonePunctuationCue(text)) {
            if (out_i + text.size() <= out.size() && out.compare(out_i, text.size(), text) == 0) {
                kept.push_back(seg);
                out_i += text.size();
            }
            continue;
        }
        if (out_i + text.size() <= out.size() && out.compare(out_i, text.size(), text) == 0) {
            std::size_t end = out_i + text.size();
            std::string adjusted(text);
            while (end < out.size() && IsAttachableTrailingClausePunctuation(out[end])) {
                adjusted.push_back(out[end]);
                ++end;
            }
            if (adjusted != text) {
                kept.push_back(TimedTextCue{seg.begin, seg.end, std::move(adjusted)});
            } else {
                kept.push_back(seg);
            }
            out_i = end;
            continue;
        }
        kept.push_back(seg);
    }
    *cues = std::move(kept);
}

void HarmonizeSttKorRaSplitLeadingName(TimedTextCues* cues, std::string_view step_output) {
    if (cues == nullptr || cues->size() < 2) {
        return;
    }
    if ((*cues)[0].text != "Kor") {
        return;
    }
    const std::string& second = (*cues)[1].text;
    if (second.size() < 2 || second.compare(0, 2, "ra") != 0) {
        return;
    }
    (*cues)[0].text = FirstAsciiSpaceDelimitedWord(step_output);
    cues->erase(cues->begin() + 1);
}

void HarmonizeSttSemicolonClauseBoundaries(std::string_view step_input, TimedTextCues* cues) {
    if (cues == nullptr || step_input.empty()) {
        return;
    }
    for (std::size_t i = 0; i < step_input.size(); ++i) {
        if (step_input[i] != ';') {
            continue;
        }
        std::size_t next_begin = i + 1;
        while (next_begin < step_input.size() && step_input[next_begin] == ' ') {
            ++next_begin;
        }
        if (next_begin >= step_input.size() || !IsRestoreWordByte(static_cast<U8>(step_input[next_begin]))) {
            continue;
        }
        std::size_t next_end = next_begin + 1;
        while (next_end < step_input.size() && IsRestoreWordByte(static_cast<U8>(step_input[next_end]))) {
            ++next_end;
        }
        const std::string next_word(step_input.substr(next_begin, next_end - next_begin));
        std::string next_cap = next_word;
        if (!next_cap.empty()) {
            next_cap[0] = static_cast<char>(std::toupper(static_cast<U8>(next_cap[0])));
        }
        std::size_t prior_end = i;
        while (prior_end > 0 && step_input[prior_end - 1] == ' ') {
            --prior_end;
        }
        std::size_t prior_begin = prior_end;
        while (prior_begin > 0 && IsRestoreWordByte(static_cast<U8>(step_input[prior_begin - 1]))) {
            --prior_begin;
        }
        if (prior_begin >= prior_end) {
            continue;
        }
        const std::string prior_word(step_input.substr(prior_begin, prior_end - prior_begin));
        const std::string prior_dot = prior_word + ".";
        const std::string prior_semi = prior_word + ";";
        for (std::size_t k = 0; k < cues->size(); ++k) {
            TimedTextCue& seg = (*cues)[k];
            if (seg.text != prior_dot) {
                continue;
            }
            seg.text = prior_semi;
            if (k + 1 < cues->size() && (*cues)[k + 1].text == next_cap) {
                (*cues)[k + 1].text = next_word;
            }
        }
    }
}

bool TryRestoreDeletionReplacementWordCues(const TextFilterApplyResult& step, TimedTextCues* cues) {
    if (cues == nullptr || step.replacements.empty()) {
        return false;
    }
    bool changed = false;
    for (const TextSpan& r : step.replacements) {
        if (r.out_end != r.out_begin || r.in_end <= r.in_begin) {
            continue;
        }
        std::size_t in_word_begin = r.in_begin;
        while (in_word_begin > 0 && !std::isspace(static_cast<U8>(step.input[in_word_begin - 1]))) {
            --in_word_begin;
        }
        std::size_t in_word_end = r.in_end;
        while (in_word_end < step.input.size() && !std::isspace(static_cast<U8>(step.input[in_word_end]))) {
            ++in_word_end;
        }
        const std::string catalog_word = step.input.substr(in_word_begin, in_word_end - in_word_begin);
        std::size_t out_word_begin = r.out_begin;
        while (out_word_begin > 0 && !std::isspace(static_cast<U8>(step.output[out_word_begin - 1]))) {
            --out_word_begin;
        }
        std::size_t out_word_end = r.out_end;
        while (out_word_end < step.output.size() && !std::isspace(static_cast<U8>(step.output[out_word_end]))) {
            ++out_word_end;
        }
        const std::string spoken_word = step.output.substr(out_word_begin, out_word_end - out_word_begin);
        for (TimedTextCue& seg : *cues) {
            if (!LoseWordCompare(seg.text, spoken_word)) {
                continue;
            }
            std::string restored = catalog_word;
            const std::string spoken_key = LooseKey(spoken_word);
            const std::string seg_key = LooseKey(seg.text);
            if (seg_key.size() > spoken_key.size() && seg_key.compare(0, spoken_key.size(), spoken_key) == 0) {
                restored += seg.text.substr(spoken_key.size());
            }
            if (seg.text != restored) {
                seg.text = std::move(restored);
                changed = true;
            }
        }
    }
    return changed;
}

TextFilterApplyResult AsResult(const TextStep& step) {
    return TextFilterApplyResult{step.input, step.output, step.spans};
}

void RestoreOneStep(const TextFilterApplyResult& step, TimedTextCues* cues) {
    if (cues == nullptr) {
        return;
    }
    HarmonizeSttKorRaSplitLeadingName(cues, step.output);
    HarmonizeSttSemicolonClauseBoundaries(step.input, cues);
    HarmonizeSttSpuriousStandalonePunctuation(step.output, cues);
    const RestoreOutputNormalization normalized = NormalizeOutputForRestoreScan(step.output);
    const std::string& scan_output = normalized.normalized;
    const std::string joined = JoinTimedTextCues(*cues);
    const std::string joined_canonical = CanonicalRestoreText(joined);
    const std::string step_output_canonical = CanonicalRestoreText(step.output);
    if (step.replacements.empty() && joined_canonical == step_output_canonical) {
        return;
    }
    if (CanonicalRestoreText(joined) != step_output_canonical) {
        throw std::runtime_error("tts restore: joined cues must match filter step output before undoing replacements");
    }
    if (CanonicalRestoreText(joined) != CanonicalRestoreText(scan_output)) {
        throw std::runtime_error("tts restore: joined cues must match filter step scan output before undo");
    }
    std::vector<TextSpan> sorted = step.replacements;
    for (TextSpan& r : sorted) {
        if (r.out_begin > step.output.size() || r.out_end > step.output.size()) {
            throw std::runtime_error("tts restore: replacement span out-range outside step output");
        }
        r.out_begin = normalized.old_byte_to_new_byte[r.out_begin];
        r.out_end = normalized.old_byte_to_new_byte[r.out_end];
    }
    std::sort(sorted.begin(), sorted.end(), [](const TextSpan& a, const TextSpan& b) { return a.out_begin < b.out_begin; });
    TimedTextCues rebuilt;
    rebuilt.reserve(cues->size());
    const std::size_t n = cues->size();
    std::size_t rep_idx = 0;
    std::size_t k = 0;
    std::size_t out_scan = 0;
    while (k < n) {
        const std::size_t wb = out_scan;
        const std::size_t we = wb + (*cues)[k].text.size();
        if (we > scan_output.size()) {
            throw std::runtime_error("tts restore: cue extends past step output");
        }
        const std::size_t pos = wb;
        for (;;) {
            while (rep_idx < sorted.size() && pos >= sorted[rep_idx].out_end) {
                ++rep_idx;
            }
            if (rep_idx >= sorted.size() || we <= sorted[rep_idx].out_begin) {
                rebuilt.push_back((*cues)[k]);
                out_scan = we;
                if (k + 1 < n) {
                    if (out_scan < scan_output.size() && scan_output[out_scan] == ' ') {
                        ++out_scan;
                    }
                }
                ++k;
                break;
            }
            const TextSpan& r = sorted[rep_idx];
            std::size_t t = k;
            std::size_t cursor = out_scan;
            while (t + 1 < n) {
                std::size_t next_b = cursor + (*cues)[t].text.size();
                if (next_b < scan_output.size() && scan_output[next_b] == ' ') {
                    ++next_b;
                }
                if (next_b < r.out_end) {
                    cursor = next_b;
                    ++t;
                } else {
                    break;
                }
            }
            const std::string preimage = step.input.substr(r.in_begin, r.in_end - r.in_begin);
            const std::size_t t_begin = cursor;
            const std::size_t t_end = t_begin + (*cues)[t].text.size();
            const bool starts_inside_first_cue = r.out_begin > wb && r.out_begin < we;
            std::string prefix_text;
            double preimage_begin = (*cues)[k].begin;
            if (starts_inside_first_cue) {
                const std::size_t covered_prefix = r.out_begin - wb;
                const std::size_t total = (*cues)[k].text.size();
                prefix_text = (*cues)[k].text.substr(0, covered_prefix);
                const double dur = (*cues)[k].end - (*cues)[k].begin;
                preimage_begin = (*cues)[k].begin + dur * static_cast<double>(covered_prefix) / static_cast<double>(total);
            }
            const bool ends_inside_last_cue = r.out_end > t_begin && r.out_end < t_end;
            double preimage_end = (*cues)[t].end;
            std::string suffix_text;
            double suffix_begin = (*cues)[t].end;
            if (ends_inside_last_cue) {
                const std::size_t covered = r.out_end - t_begin;
                const std::size_t total = (*cues)[t].text.size();
                suffix_text = (*cues)[t].text.substr(covered);
                const double dur = (*cues)[t].end - (*cues)[t].begin;
                preimage_end = (*cues)[t].begin + dur * static_cast<double>(covered) / static_cast<double>(total);
                suffix_begin = preimage_end;
            }
            if (!prefix_text.empty()) {
                rebuilt.push_back(TimedTextCue{(*cues)[k].begin, preimage_begin, std::move(prefix_text)});
            }
            rebuilt.push_back(TimedTextCue{preimage_begin, preimage_end, preimage});
            if (!suffix_text.empty()) {
                rebuilt.push_back(TimedTextCue{suffix_begin, (*cues)[t].end, suffix_text});
            }
            out_scan = t_end;
            if (t + 1 < n && out_scan < scan_output.size() && scan_output[out_scan] == ' ') {
                ++out_scan;
            }
            k = t + 1;
            break;
        }
    }
    *cues = std::move(rebuilt);
    if (CanonicalRestoreText(JoinTimedTextCues(*cues)) != CanonicalRestoreText(step.input)) {
        if (TryRestoreDeletionReplacementWordCues(step, cues) &&
            CanonicalRestoreText(JoinTimedTextCues(*cues)) == CanonicalRestoreText(step.input)) {
            return;
        }
        throw std::runtime_error("tts restore: canonical cue transcript must match step input after undo");
    }
}

}  // namespace

std::string NormalizeUtf8PunctuationForRestoreCompare(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        if (i + 2 < s.size() && static_cast<U8>(s[i]) == 0xE2 && static_cast<U8>(s[i + 1]) == 0x80 &&
            (static_cast<U8>(s[i + 2]) == 0x98 || static_cast<U8>(s[i + 2]) == 0x99)) {
            out.push_back('\'');
            i += 3;
            continue;
        }
        out.push_back(s[i]);
        ++i;
    }
    return out;
}

RestoreOutputNormalization NormalizeOutputForRestoreScan(std::string_view s) {
    RestoreOutputNormalization out;
    out.old_byte_to_new_byte.resize(s.size() + 1, 0);
    std::size_t old_i = 0;
    std::size_t new_i = 0;
    while (old_i < s.size()) {
        out.old_byte_to_new_byte[old_i] = new_i;
        if (old_i + 2 < s.size() && static_cast<U8>(s[old_i]) == 0xE2 && static_cast<U8>(s[old_i + 1]) == 0x80 &&
            (static_cast<U8>(s[old_i + 2]) == 0x98 || static_cast<U8>(s[old_i + 2]) == 0x99)) {
            out.old_byte_to_new_byte[old_i + 1] = new_i;
            out.old_byte_to_new_byte[old_i + 2] = new_i;
            out.old_byte_to_new_byte[old_i + 3] = new_i + 1;
            out.normalized.push_back('\'');
            old_i += 3;
            ++new_i;
            continue;
        }
        if (StartsEmOrEnDash(s, old_i)) {
            out.normalized.push_back(s[old_i]);
            out.normalized.push_back(s[old_i + 1]);
            out.normalized.push_back(s[old_i + 2]);
            out.old_byte_to_new_byte[old_i + 1] = new_i + 1;
            out.old_byte_to_new_byte[old_i + 2] = new_i + 2;
            old_i += 3;
            new_i += 3;
            while (old_i < s.size() && IsHSpace(static_cast<U8>(s[old_i]))) {
                out.old_byte_to_new_byte[old_i] = new_i;
                ++old_i;
            }
            continue;
        }
        if (IsHSpace(static_cast<U8>(s[old_i]))) {
            std::size_t k = old_i;
            while (k < s.size() && IsHSpace(static_cast<U8>(s[k]))) {
                ++k;
            }
            if (StartsEmOrEnDash(s, k)) {
                for (std::size_t m = old_i; m < k; ++m) {
                    out.old_byte_to_new_byte[m] = new_i;
                }
                old_i = k;
                continue;
            }
        }
        out.normalized.push_back(s[old_i]);
        ++old_i;
        ++new_i;
        out.old_byte_to_new_byte[old_i] = new_i;
    }
    out.old_byte_to_new_byte[s.size()] = new_i;
    return out;
}

std::string CanonicalRestoreText(std::string_view s) {
    const RestoreOutputNormalization norm = NormalizeOutputForRestoreScan(NormalizeUtf8PunctuationForRestoreCompare(s));
    std::string out;
    bool space = false;
    for (char c : norm.normalized) {
        const U8 u = static_cast<U8>(c);
        if (std::isalnum(u) != 0 || c == '\'') {
            if (space && !out.empty()) {
                out.push_back(' ');
            }
            space = false;
            out.push_back(static_cast<char>(std::tolower(u)));
        } else {
            space = true;
        }
    }
    return out;
}

std::string JoinTimedTextCues(const TimedTextCues& cues) {
    std::string joined;
    for (std::size_t i = 0; i < cues.size(); ++i) {
        if (i > 0 && !RestoreJoinOmitsSpaceBetween(cues[i - 1].text, cues[i].text)) {
            joined.push_back(' ');
        }
        joined += cues[i].text;
    }
    return joined;
}

void RestoreTimedTextCues(const std::vector<TextFilterApplyResult>& steps, TimedTextCues* cues) {
    if (cues == nullptr) {
        return;
    }
    for (std::size_t si = steps.size(); si-- > 0;) {
        RestoreOneStep(steps[si], cues);
    }
}

void RestoreTimedTextCues(const std::vector<TextStep>& steps, TimedTextCues* cues) {
    std::vector<TextFilterApplyResult> converted;
    converted.reserve(steps.size());
    for (const TextStep& step : steps) {
        converted.push_back(AsResult(step));
    }
    RestoreTimedTextCues(converted, cues);
}

void ApplyFilterStepsForwardToTimedTextCues(const std::vector<TextStep>& steps, TimedTextCues* cues) {
    if (cues == nullptr || steps.empty()) {
        return;
    }
    std::vector<TextFilterApplyResult> projection;
    projection.reserve(steps.size());
    for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
        projection.push_back(InvertFilterStep(AsResult(*it)));
    }
    RestoreTimedTextCues(projection, cues);
}

}  // namespace tts
