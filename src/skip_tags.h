// How a <skip> is said (see Skip in tts.h): its place in the text, the draws, and the hold and
// level marks it becomes for the engine. The rules were chosen by ear
// (docs/skip.md). Header only: the engine and the tests use it.
#ifndef TTS_SRC_SKIP_TAGS_H_
#define TTS_SRC_SKIP_TAGS_H_

#include "mark_tags.h"
#include "tts/tts.h"
#include "word_text.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tts::internal {

inline constexpr int kMaxRepetitions = 8;
/// How long a hesitant skip's "uh" is held, and the silence after it before the filler.
/// Chosen by ear: a shorter "uh", or one run into the filler, does not sound like looking for the place.
inline constexpr double kHesitationSeconds = 0.55;
inline constexpr double kHesitationPauseSeconds = 0.2;
/// The silence before it: the reader stops first.
inline constexpr double kPauseBeforeHesitationSeconds = 0.2;

/// How many repetitions `repetitions="auto"` gives, and from what: the length of the skipped text
/// and the voice. From recordings of 16 skips by people reading aloud:
///   - the whole skip lasts about kSkipBaseSeconds + kSkipSecondsPerWord a skipped word;
///   - a hesitant skip's hesitation takes its own length out of that; a plain one has none;
///   - the rest is the filler, divided by one repetition's length in this voice at this speed,
///     measured from the voice's own synthesis of the run (so a voice's speed counts);
///   - rounded, and kept from kMinAutoRepetitions to kMaxAutoRepetitions: the recordings ran three
///     or five, never fewer or more.
/// Not used: the skip's place. The recordings do not say where in the text each skip was, so a
/// skip at the end is not made shorter.
inline constexpr double kSkipBaseSeconds = 0.85;
inline constexpr double kSkipSecondsPerWord = 0.075;
inline constexpr int kMinAutoRepetitions = 3;
inline constexpr int kMaxAutoRepetitions = 5;

struct AutoRepetitions {
    std::size_t skipped_words = 0;
    double target_seconds = 0.0;      // the whole skip
    double hesitation_seconds = 0.0;  // taken out of it
    double repetition_seconds = 0.0;  // one repetition of the filler in this voice
    double exact = 0.0;               // (target - hesitation) / repetition, before rounding
    int count = 0;
};

/// A plain skip has no hesitation and no pauses, so the timing above leaves its filler
/// longer than five mutters for any length: "auto" follows the skipped words instead, a line through
/// a 3-word skip read with three and an 8-word one with five (chosen by ear), from
/// kMinPlainAutoRepetitions (one or two words) to kMaxAutoRepetitions.
inline constexpr double kPlainBaseRepetitions = 1.8;
inline constexpr double kPlainRepetitionsPerWord = 0.4;
inline constexpr int kMinPlainAutoRepetitions = 2;

inline AutoRepetitions PlainAutoRepetitionsFor(std::size_t skipped_words) {
    AutoRepetitions out;
    out.skipped_words = skipped_words;
    out.exact = kPlainBaseRepetitions + kPlainRepetitionsPerWord * static_cast<double>(skipped_words);
    out.count = std::clamp(static_cast<int>(std::lround(out.exact)), kMinPlainAutoRepetitions, kMaxAutoRepetitions);
    return out;
}

inline AutoRepetitions AutoRepetitionsFor(std::size_t skipped_words, double hesitation_seconds,
                                          double repetition_seconds) {
    AutoRepetitions out;
    out.skipped_words = skipped_words;
    out.target_seconds = kSkipBaseSeconds + kSkipSecondsPerWord * static_cast<double>(skipped_words);
    out.hesitation_seconds = hesitation_seconds;
    out.repetition_seconds = repetition_seconds;
    out.exact = repetition_seconds > 0.0 ? (out.target_seconds - hesitation_seconds) / repetition_seconds : 0.0;
    out.count = std::clamp(static_cast<int>(std::lround(out.exact)), kMinAutoRepetitions, kMaxAutoRepetitions);
    return out;
}

/// The words of a skip, as a reader counts them: runs between spaces with a letter or digit.
inline std::size_t CountWords(std::string_view text) {
    std::size_t n = 0;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.size(), text.find_first_of(" \t\r\n", at));
        n += IsWordText(text.substr(at, end - at)) ? 1 : 0;
        at = end + 1;
    }
    return n;
}

/// One repetition's length of a filler word in the reader's voice, in seconds.
using RepetitionSeconds = std::function<double(const std::string& word)>;

/// One skip as the engine will say it.
struct SkipPlan {
    std::string text;           // the skipped words
    std::string type;           // "hesitant" or "plain"
    std::string word;           // "dah", "tah", "blah" or "yada"
    int repetitions = 3;
    bool repetitions_auto = false;
    AutoRepetitions auto_repetitions;  // how "auto" chose, when it did
    std::string place;          // "start", "middle" or "end"
    std::string hesitation;     // "uh" or empty
    std::string hesitation_phonemes;
    double hesitation_seconds = 0.0;  // the length drawn for it
    double pause_seconds = 0.0;       // the silence after it, before the filler
    double pause_before_seconds = 0.0;  // the silence before it
    std::string filler;         // the filler as the voice is given it: "[dadada](/dˌʌdˌʌdˈʌ/)"
    std::string filler_phonemes;
    double level_from = 0.8;
    double level_to = 0.8;
};

/// The level of a skip against the reading: a little under it (about four fifths).
inline constexpr double kSkipLevel = 0.8;
/// Where "blah-blah-blah" fades to: its first syllable is the strongest.
inline constexpr double kBlahLevelEnd = 0.5;
/// The filler is a mutter: said faster and quieter than the reading. Real skims run 0.16 to 0.38 s a
/// syllable, the quick ones 0.16 to 0.19 s; the voice says
/// "dah" at about 0.25 s inside a sentence. The filler is said on its own at the pace that gives
/// kMutterSyllableSeconds a repetition (from half to twice the reading's pace: alone, the voice runs
/// a long run such as five "dah" at under 0.1 s a syllable, a rattle), at
/// kMutterLevel of the reading (at 0.8 and reading pace a listener who was not told took the filler for a bug).
inline constexpr double kMutterSyllableSeconds = 0.17;
inline constexpr double kMutterLevel = 0.5;

namespace skip_detail {

inline bool HasLetterOrDigit(std::string_view text) { return IsWordText(text); }

/// `text` with every tag (`<...>`) and every skip's words taken out: what is read around a skip.
inline std::string ReadAround(std::string_view text) {
    std::string out;
    std::size_t at = 0;
    while (at < text.size()) {
        if (text[at] == '<') {
            const std::size_t close = text.find('>', at);
            if (close == std::string_view::npos) {
                out.append(text.substr(at));
                break;
            }
            if (text.substr(at, 5) == "<skip" && at + 5 < text.size() && (text[at + 5] == ' ' || text[at + 5] == '>')) {
                const std::size_t end = text.find("</skip>", close);
                at = end == std::string_view::npos ? text.size() : end + 7;
            } else {
                at = close + 1;
            }
            continue;
        }
        out.push_back(text[at++]);
    }
    return out;
}

inline std::uint64_t Fnv1a(std::string_view text) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

inline std::string Attribute(const MarkTag& tag, const std::string& key) {
    const auto it = tag.attributes.find(key);
    return it == tag.attributes.end() ? "" : it->second;
}

inline std::string Format(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    return buffer;
}

}  // namespace skip_detail

/// Syllables in one repetition of a filler: two in "yada", one in the others.
inline int FillerSyllables(const std::string& word) { return word == "yada" ? 2 : 1; }

/// The filler's phonemes and its written word for `repetitions` syllables, one quick run.
inline std::pair<std::string, std::string> FillerRun(const std::string& word, int repetitions) {
    struct Kind {
        const char* name;
        const char* written;
        const char* first;   // the first syllable
        const char* middle;  // each syllable between the first and the last
        const char* last;
    };
    // dah and tah rise to the last syllable; blah starts strongest and falls. yada is joined, its
    // first and last at full stress and any between weaker (a weaker first one loses the phrase's
    // opening beat).
    static const Kind kinds[] = {
        {"dah", "da", "dˌʌ", "dˌʌ", "dˈʌ"},
        {"tah", "ta", "tˌʌ", "tˌʌ", "tˈɑ"},
        {"blah", "bla", "blˈʌ", "blʌ", "blʌ"},
        {"yada", "yada", "jˈædə", "jˌædə", "jˈædə"},
    };
    for (const Kind& kind : kinds) {
        if (word != kind.name) {
            continue;
        }
        std::string phonemes;
        std::string written;
        for (int i = 0; i < repetitions; ++i) {
            const bool only = repetitions == 1;
            phonemes += only ? (word == "blah" ? kind.first : kind.last)
                             : i == 0 ? kind.first : i + 1 == repetitions ? kind.last : kind.middle;
            written += kind.written;
        }
        return {phonemes, written};
    }
    throw std::runtime_error("<skip> word=\"" + word + "\": give dah, tah, blah or yada");
}

/// `text` with each <skip> told its place (`place="start|middle|end"`) in the whole text, unless
/// it says one already: Speak does this before the text is split into voice parts, so a skip at
/// the end of a voice span followed by more text is in the middle.
inline std::string PlaceSkips(std::string_view text) {
    std::string out;
    std::size_t at = 0;
    for (const MarkTag& tag : FindMarkTags(text)) {
        if (tag.kind != "skip" || !tag.open) {
            continue;
        }
        out.append(text.substr(at, tag.end - at));
        at = tag.end;
        if (tag.attributes.count("place") != 0) {
            continue;
        }
        const std::size_t close = text.find("</skip>", tag.end);
        const bool before = skip_detail::HasLetterOrDigit(skip_detail::ReadAround(text.substr(0, tag.begin)));
        const bool after = skip_detail::HasLetterOrDigit(
            skip_detail::ReadAround(text.substr(close == std::string_view::npos ? text.size() : close + 7)));
        const std::string place = !before ? "start" : !after ? "end" : "middle";
        out.insert(out.size() - 1, " place=\"" + place + "\"");
    }
    out.append(text.substr(at));
    return out;
}

/// The draws of one skip, from a seed of the voice, the text and the skip's index in it.
inline SkipPlan PlanSkip(const MarkTag& tag, const std::string& words, const std::string& voice,
                         std::string_view text, std::size_t index, const RepetitionSeconds& repetition_seconds) {
    SkipPlan plan;
    plan.text = words;
    if (!skip_detail::HasLetterOrDigit(words)) {
        throw std::runtime_error("a <skip> with no word in it");
    }
    plan.word = skip_detail::Attribute(tag, "word");
    if (plan.word.empty()) {
        throw std::runtime_error("<skip> needs word=\"dah|tah|blah|yada\"");
    }
    plan.place = skip_detail::Attribute(tag, "place");
    if (plan.place.empty()) {
        plan.place = "middle";
    }
    if (plan.place != "start" && plan.place != "middle" && plan.place != "end") {
        throw std::runtime_error("<skip> place=\"" + plan.place + "\": start, middle or end");
    }
    plan.type = skip_detail::Attribute(tag, "type");
    if (plan.type.empty()) {
        plan.type = plan.place == "middle" ? "hesitant" : "plain";
    }
    if (plan.type != "hesitant" && plan.type != "plain") {
        throw std::runtime_error("<skip> type=\"" + plan.type + "\": hesitant or plain");
    }
    const std::string repetitions = skip_detail::Attribute(tag, "repetitions");
    if (repetitions.empty() || repetitions == "auto") {
        plan.repetitions_auto = true;
    } else {
        std::size_t used = 0;
        int n = 0;
        try {
            n = std::stoi(repetitions, &used);
        } catch (const std::exception&) {
            used = 0;
        }
        if (used != repetitions.size() || n < 1 || n > kMaxRepetitions) {
            throw std::runtime_error("<skip> repetitions=\"" + repetitions + "\": auto, or 1 to " +
                                     std::to_string(kMaxRepetitions));
        }
        plan.repetitions = n;
    }
    std::mt19937_64 random(skip_detail::Fnv1a(voice + "\x1f" + std::string(text) + "\x1f" + std::to_string(index)));
    // From 0 to 1. Written out because the standard leaves std::uniform_real_distribution to each
    // library; this is what libc++ gives.
    const auto uniform = [&random]() { return static_cast<double>(random()) / 18446744073709551616.0; };
    if (plan.type == "hesitant") {
        // The one hesitation chosen by ear: "uh" from a long ʌ (its own length lets
        // it reach 0.55 s well inside the hold's limit), then a pause. Others are added when heard.
        plan.hesitation = "uh";
        plan.hesitation_phonemes = "ˈʌː";
        plan.hesitation_seconds = kHesitationSeconds;
        plan.pause_seconds = kHesitationPauseSeconds;
        plan.pause_before_seconds = kPauseBeforeHesitationSeconds;
    }
    if (plan.repetitions_auto) {
        if (!repetition_seconds) {
            throw std::runtime_error("<skip> repetitions=\"auto\" needs the voice to measure its filler");
        }
        plan.auto_repetitions =
            plan.type == "plain"
                ? PlainAutoRepetitionsFor(CountWords(words))
                : AutoRepetitionsFor(CountWords(words),
                                     plan.hesitation_seconds + plan.pause_seconds + plan.pause_before_seconds,
                                     repetition_seconds(plan.word));
        plan.repetitions = plan.auto_repetitions.count;
    }
    const auto [phonemes, written] = FillerRun(plan.word, plan.repetitions);
    plan.filler_phonemes = phonemes;
    plan.filler = "[" + written + "](/" + phonemes + "/)";
    const bool hesitant = plan.type == "hesitant";
    if (plan.word == "yada" && plan.repetitions >= 3 && uniform() < 0.5) {
        // "yada, yada-yada": the first apart, the rest joined.
        const auto [rest_phonemes, rest_written] = FillerRun("yada", plan.repetitions - 1);
        const std::string first = FillerRun("yada", 1).first;
        plan.filler_phonemes = first + ", " + rest_phonemes;
        plan.filler = "[yada](/" + first + "/), [" + rest_written + "](/" + rest_phonemes + "/)";
    }
    // A hesitant reader has lost the place, not dropped their voice: the filler is at the
    // reading's level. A plain one is muttered under it.
    plan.level_from = hesitant ? 1.0 : kSkipLevel;
    plan.level_to = plan.word == "blah" ? plan.level_from * kBlahLevelEnd / kSkipLevel : plan.level_from;
    return plan;
}

/// `text` with each <skip> replaced by the hold and level marks that say it, and the plans, in
/// order. `voice` keys the draws (the reader's own voice, so a blend draws the same).
inline std::string ExpandSkips(std::string_view text, const std::string& voice, std::vector<SkipPlan>* plans,
                               const RepetitionSeconds& repetition_seconds = nullptr) {
    std::string out;
    std::size_t at = 0;
    const std::vector<MarkTag> tags = FindMarkTags(text);
    for (std::size_t i = 0; i < tags.size(); ++i) {
        const MarkTag& tag = tags[i];
        if (tag.kind != "skip" || !tag.open) {
            continue;
        }
        const MarkTag& close = tags.at(i + 1);
        std::string words(text.substr(tag.end, close.begin - tag.end));
        const std::size_t a = words.find_first_not_of(" \t\r\n");
        const std::size_t b = words.find_last_not_of(" \t\r\n");
        words = a == std::string::npos ? "" : words.substr(a, b + 1 - a);
        const SkipPlan plan = PlanSkip(tag, words, voice, text, plans->size(), repetition_seconds);
        out.append(text.substr(at, tag.begin - at));
        out += "<level from=\"" + skip_detail::Format(plan.level_from) + "\" to=\"" +
               skip_detail::Format(plan.level_to) + "\" skip=\"" + std::to_string(plans->size()) + "\">";
        if (!plan.hesitation.empty()) {
            out += "<hold seconds=\"" + skip_detail::Format(plan.hesitation_seconds) + "\" most=\"" +
                   skip_detail::Format(kMaxSkipHoldFactor) + "\">[" + plan.hesitation + "](/" +
                   plan.hesitation_phonemes + "/)</hold> ";
        }
        out += plan.filler + (plan.place == "end" ? "." : ",") + "</level>";
        at = close.end;
        plans->push_back(plan);
    }
    out.append(text.substr(at));
    return out;
}

/// Throws when a caller's text has the attribute the library itself writes for a <skip>.
inline void RefuseSkipLevels(std::string_view text) {
    for (const internal::MarkTag& tag : internal::FindMarkTags(text)) {
        if (tag.kind == "level" && tag.attributes.count("skip") != 0) {
            throw std::runtime_error("<level skip=...> is written by the library for a <skip>: give a <skip>");
        }
    }
}

}  // namespace tts::internal

#endif  // TTS_SRC_SKIP_TAGS_H_
