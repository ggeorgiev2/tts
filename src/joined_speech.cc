#include "joined_speech.h"

#include "loudness.h"
#include "skip_times.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace tts::internal {
namespace {

// The samples [from, to) worth keeping at a join: the silence before the first sound (when
// `trim_front`) and after the last (when `trim_back`) cut to 50 ms. Sound is louder than -40 dB.
std::pair<std::size_t, std::size_t> SpeechSpan(const std::vector<float>& samples, int sample_rate,
                                               bool trim_front, bool trim_back) {
    constexpr float kSound = 0.01f;
    const auto pad = static_cast<std::size_t>(0.05 * sample_rate);
    std::size_t first = 0;
    while (first < samples.size() && std::abs(samples[first]) < kSound) {
        ++first;
    }
    if (first == samples.size()) {
        return {0, samples.size()};
    }
    std::size_t last = samples.size();
    while (last > first && std::abs(samples[last - 1]) < kSound) {
        --last;
    }
    const std::size_t from = trim_front && first > pad ? first - pad : 0;
    const std::size_t to = trim_back ? std::min(samples.size(), last + pad) : samples.size();
    return {from, to};
}

}  // namespace

Speech SpeakJoined(const std::string& text, const SpeakOptions& options, const SayPart& say) {
    const std::vector<VoicePart> parts = SplitVoiceParts(text, options);
    // Voice tags around nothing (or only spaces) say nothing, as an empty text does.
    if (parts.empty()) {
        return say("", options, nullptr);
    }
    if (parts.size() == 1 && parts[0].text == text) {
        return say(text, options, nullptr);
    }
    // Each part in its voice, one after another: a pause where the voice changes, each part
    // as loud as the text in the call's own voice (or the first part, when there is none).
    // A part that is only a skip (no word read) is said in the reader's own voice at its own
    // level: it is never the reference and is not levelled, so its filler stays under the reading.
    std::vector<Speech> spoken;
    std::vector<double> reading(parts.size(), 0.0);  // see SpeakMarked
    std::size_t reference = 0;
    bool found = false;
    const auto skip_only = [](const Speech& s) { return s.words.empty() && !s.skips.empty(); };
    for (std::size_t i = 0; i < parts.size(); ++i) {
        spoken.push_back(say(parts[i].text, parts[i].options, &reading[i]));
        const SpeakOptions& o = parts[i].options;
        if (!found && !skip_only(spoken.back()) && o.voice == options.voice && o.like == options.like &&
            o.like_share == options.like_share && o.effect == options.effect &&
            o.speed == options.speed) {
            reference = i;
            found = true;
        }
    }
    if (!found) {
        for (std::size_t i = 0; i < spoken.size(); ++i) {
            if (!skip_only(spoken[i])) {
                reference = i;
                break;
            }
        }
    }
    const double target =
        reading[reference] > 0.0 ? reading[reference] : SpeechLevel(spoken[reference].samples);
    Speech out;
    out.identity = spoken[reference].identity;
    out.identity.voice.clear();
    std::vector<std::string> voices;
    for (std::size_t i = 0; i < spoken.size(); ++i) {
        Speech& part = spoken[i];
        out.sample_rate = part.sample_rate;
        if (i > 0) {
            out.samples.insert(out.samples.end(),
                               static_cast<std::size_t>(kVoiceChangePauseSeconds * part.sample_rate), 0.0f);
        }
        // The engine leaves silence before and after each part (about 0.3 s and up to 0.9 s):
        // trimmed at a join, so the pause there is the one pause, not three.
        const auto [keep_from, keep_to] = SpeechSpan(part.samples, part.sample_rate, i > 0,
                                                     i + 1 < spoken.size());
        const double cut_s = static_cast<double>(keep_from) / part.sample_rate;
        part.samples = std::vector<float>(part.samples.begin() + static_cast<long>(keep_from),
                                          part.samples.begin() + static_cast<long>(keep_to));
        for (Word& word : part.words) {
            word.start = std::max(0.0, word.start - cut_s);
            word.end = std::min(part.Seconds(), std::max(word.start, word.end - cut_s));
        }
        const double level = skip_only(part)   ? 0.0
                             : reading[i] > 0.0 ? reading[i]
                                                : SpeechLevel(part.samples);
        const float gain = level > 0.0 && target > 0.0
                               ? static_cast<float>(std::clamp(target / level, 0.5, 2.0))
                               : 1.0f;
        const double offset = out.Seconds();
        for (float sample : part.samples) {
            out.samples.push_back(std::clamp(sample * gain, -1.0f, 1.0f));
        }
        for (Hold hold : part.holds) {
            hold.word += out.words.size();
            out.holds.push_back(std::move(hold));
        }
        for (Skip skip : part.skips) {
            for (double* t : SkipTimes(&skip)) {
                *t = std::max(0.0, *t - cut_s) + offset;
            }
            out.skips.push_back(std::move(skip));
        }
        for (Word word : part.words) {
            word.start += offset;
            word.end += offset;
            out.words.push_back(std::move(word));
        }
        out.phonemes += (out.phonemes.empty() || part.phonemes.empty() ? "" : "\n") + part.phonemes;
        if (std::find(voices.begin(), voices.end(), part.identity.voice) == voices.end()) {
            voices.push_back(part.identity.voice);
            out.identity.voice += (out.identity.voice.empty() ? "" : " | ") + part.identity.voice;
        }
    }
    if (spoken.size() > 1) {
        out.identity.voice += std::string(" | parts@") + kPartsRevision;
    }
    return out;
}

}  // namespace tts::internal
