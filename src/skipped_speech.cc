#include "skipped_speech.h"

#include "loudness.h"
#include "marked_speech.h"
#include "skip_tags.h"
#include "skip_times.h"
#include "utf.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

namespace tts::internal {
namespace {

// Each skip's said words (hesitation and filler) leave `words` for a Skip with their times;
// its hold leaves `holds`.
void TakeOutSkips(const std::vector<internal::SkipPlan>& plans,
                         const std::vector<std::pair<std::size_t, std::size_t>>& spans, Speech* speech) {
    std::vector<bool> gone(speech->words.size(), false);
    for (std::size_t k = 0; k < plans.size(); ++k) {
        const internal::SkipPlan& plan = plans[k];
        const auto [first, last] = spans[k];
        Skip skip;
        skip.text = plan.text;
        skip.type = plan.type;
        skip.word = plan.word;
        skip.repetitions = plan.repetitions;
        skip.repetitions_auto = plan.repetitions_auto;
        skip.skipped_words = internal::CountWords(plan.text);
        if (plan.repetitions_auto) {
            skip.target_seconds = plan.auto_repetitions.target_seconds;
            skip.repetition_seconds = plan.auto_repetitions.repetition_seconds;
            skip.exact_repetitions = plan.auto_repetitions.exact;
        }
        skip.place = plan.place;
        skip.hesitation = plan.hesitation;
        skip.start = speech->words[first].start;
        skip.end = speech->words[last].end;
        std::size_t filler = first;
        skip.phonemes = plan.filler_phonemes;
        if (!plan.hesitation.empty()) {
            skip.hesitation_start = speech->words[first].start;
            skip.hesitation_end = speech->words[first].end;
            filler = first + 1;
            skip.phonemes = plan.hesitation_phonemes + " " + plan.filler_phonemes;
            for (auto it = speech->holds.begin(); it != speech->holds.end(); ++it) {
                if (it->word == first) {
                    skip.own_seconds = it->own_seconds;
                    skip.seconds = it->seconds;
                    skip.factor = it->factor;
                    speech->holds.erase(it);
                    break;
                }
            }
        }
        skip.filler_start = speech->words[filler].start;
        skip.filler_end = speech->words[last].end;
        for (std::size_t i = first; i <= last; ++i) {
            gone[i] = true;
        }
        speech->skips.push_back(skip);
    }
    std::vector<std::size_t> index(speech->words.size(), 0);
    std::vector<Word> kept;
    for (std::size_t i = 0; i < speech->words.size(); ++i) {
        index[i] = kept.size();
        if (!gone[i]) {
            kept.push_back(speech->words[i]);
        }
    }
    for (Hold& hold : speech->holds) {
        hold.word = index[hold.word];
    }
    speech->words = std::move(kept);
}

// `seconds` of silence near `join`; the times after the cut move. Returns (cut, seconds).
std::pair<double, double> Silence(double join, double seconds, std::size_t from_skip, Speech* speech) {
    const int sr = speech->sample_rate;
    std::vector<float>& x = speech->samples;
    const std::size_t frame = static_cast<std::size_t>(0.010 * sr);
    const std::size_t step = static_cast<std::size_t>(0.005 * sr);
    const auto sample = [&](double t) {
        return std::min(x.size(), static_cast<std::size_t>(std::lround(std::max(0.0, t) * sr)));
    };
    std::size_t best = sample(join);
    double quietest = -1.0;
    for (std::size_t s = sample(join - 0.06); s < sample(join + 0.06) && s + frame <= x.size(); s += step) {
        double energy = 0.0;
        for (std::size_t i = s; i < s + frame; ++i) {
            energy += static_cast<double>(x[i]) * x[i];
        }
        if (quietest < 0.0 || energy < quietest) {
            quietest = energy;
            best = s;
        }
    }
    const std::size_t cut = std::min(x.size(), best + frame / 2);
    const std::size_t fade = std::min({frame, cut, x.size() - cut});
    for (std::size_t i = 0; i < fade; ++i) {
        const float w = static_cast<float>(i) / static_cast<float>(fade);
        x[cut - fade + i] *= 1.0f - w;
        x[cut + i] *= w;
    }
    const std::size_t silence = static_cast<std::size_t>(std::lround(seconds * sr));
    x.insert(x.begin() + static_cast<long>(cut), silence, 0.0f);
    const double at = static_cast<double>(cut) / sr;
    const double by = static_cast<double>(silence) / sr;
    for (Word& word : speech->words) {
        if (word.start >= at) {
            word.start += by;
            word.end += by;
        } else if (word.end > at) {
            word.end = at;  // a word the cut falls in ends at it, not inside the silence
        }
    }
    for (std::size_t j = from_skip; j < speech->skips.size(); ++j) {
        for (double* t : SkipTimes(&speech->skips[j])) {
            if (*t >= at) {
                *t += by;
            }
        }
    }
    return {at, by};
}

// The silences around each hesitation that asks for them: before it (the reader stops) and
// after it (before the filler). The voice runs the words together, so each cut is the quietest
// 10 ms within 60 ms of the join, faded 10 ms each side; everything after it moves later.
void PauseInSkips(const std::vector<internal::SkipPlan>& plans, double stretch, Speech* speech) {
    for (std::size_t k = plans.size(); k-- > 0;) {
        Skip& skip = speech->skips[k];
        if (skip.hesitation.empty()) {
            continue;
        }
        // After first, so the cut before it does not move the join it looks for.
        if (plans[k].pause_seconds > 0.0) {
            const auto [at, by] = Silence(skip.filler_start, plans[k].pause_seconds / stretch, k, speech);
            skip.hesitation_end = std::min(skip.hesitation_end, at);
            skip.pause_start = at;
            skip.pause_end = at + by;
            skip.filler_start = std::max(skip.filler_start, at + by);
        }
        if (plans[k].pause_before_seconds > 0.0) {
            const auto [at, by] = Silence(skip.hesitation_start, plans[k].pause_before_seconds / stretch, k, speech);
            skip.pause_before_start = at;
            skip.pause_before_end = at + by;
            skip.hesitation_start = std::max(skip.hesitation_start, at + by);
            skip.start = at;  // the reader stops: the skip starts with the silence
        }
    }
}

// Each filler said again on its own, in place of the one said in the sentence, at the level of
// the reading's speech around it (blah still fading): a plain filler at the mutter's pace
// (kMutterSyllableSeconds) with 10 ms joins; a hesitant one as the voice says the whole run on
// its own at its own pace, kept as said. The times after it move.
void MutterFillers(Speaker& speaker, const std::vector<float>& pack, double pace, double stretch,
                   const std::vector<internal::SkipPlan>& plans, Speech* speech) {
    const double aim = internal::kMutterSyllableSeconds / stretch;
    const int sr = speech->sample_rate;
    std::vector<float>& x = speech->samples;
    const auto sample = [&](double t) {
        return std::min(x.size(), static_cast<std::size_t>(std::lround(std::max(0.0, t) * sr)));
    };
    const auto rms = [](const float* a, std::size_t n) {
        double e = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            e += static_cast<double>(a[i]) * a[i];
        }
        return n ? std::sqrt(e / static_cast<double>(n)) : 0.0;
    };
    for (std::size_t k = plans.size(); k-- > 0;) {
        Skip& skip = speech->skips[k];
        const std::size_t a = sample(skip.filler_start);
        const std::size_t b = sample(skip.filler_end);
        if (b <= a) {
            continue;
        }
        // Said once at the reading's pace to learn its length, then at the mutter's.
        const auto sounding = [](const std::vector<float>& v) {
            constexpr float kSound = 0.01f;
            std::size_t f = 0;
            while (f < v.size() && std::abs(v[f]) < kSound) {
                ++f;
            }
            std::size_t l = v.size();
            while (l > f && std::abs(v[l - 1]) < kSound) {
                --l;
            }
            return std::pair{f, l};
        };
        // A syllable's length: the sounding run, less a comma's pause inside it ("yada,
        // yada-yada"), over its syllables (two to a "yada").
        const bool comma = plans[k].filler_phonemes.find(',') != std::string::npos;
        const int syllables = std::max(1, plans[k].repetitions) * internal::FillerSyllables(plans[k].word);
        const auto syllable = [&](const std::vector<float>& v, std::size_t f, std::size_t l) {
            std::size_t gap = 0;
            if (comma) {
                constexpr float kSound = 0.01f;
                for (std::size_t i = f, run = 0; i < l; ++i) {
                    run = std::abs(v[i]) < kSound ? run + 1 : 0;
                    gap = std::max(gap, run);
                }
            }
            return static_cast<double>(l - f - gap) / sr / syllables;
        };
        const std::u32string phonemes = ToU32(plans[k].filler_phonemes);
        std::vector<float> fast;
        speaker.Infer(phonemes, pack, pace, &fast, nullptr);
        const auto [f0, l0] = sounding(fast);
        const double one = syllable(fast, f0, l0);
        // The voice does not follow its pace exactly: said again, measured, and corrected twice.
        double speed = std::clamp(one / aim, 0.5, 2.0);
        for (int pass = 0; pass < 3; ++pass) {
            fast.clear();
            speaker.Infer(phonemes, pack, pace * speed, &fast, nullptr);
            const auto [f, l] = sounding(fast);
            const double now = syllable(fast, f, l);
            if (pass == 2 || std::abs(now - aim) < 0.01) {
                break;
            }
            speed = std::clamp(speed * now / aim, 0.5, 2.0);
        }
        const auto [first, last] = sounding(fast);
        if (last <= first) {
            continue;
        }
        std::vector<float> mutter(fast.begin() + static_cast<long>(first), fast.begin() + static_cast<long>(last));
        // The reading's level: its speech in the two seconds before the skip (after it, when
        // less than half a second is read before). A reader keeps their loudness through a skip.
        const std::size_t s0 = sample(skip.start);
        const std::size_t back = static_cast<std::size_t>(2.0 * sr);
        std::vector<float> around(x.begin() + static_cast<long>(s0 > back ? s0 - back : 0),
                                  x.begin() + static_cast<long>(s0));
        if (around.size() < static_cast<std::size_t>(0.5 * sr)) {
            const std::size_t e0 = std::min(x.size(), b);
            around.assign(x.begin() + static_cast<long>(e0),
                          x.begin() + static_cast<long>(std::min(x.size(), e0 + back)));
        }
        const double reading = SpeechLevel(around);
        const double was = rms(x.data() + a, b - a);
        const double now = rms(mutter.data(), mutter.size());
        const double level_now = SpeechLevel(mutter);
        const double gain = level_now > 0.0 && reading > 0.0 ? reading / level_now
                            : now > 0.0 ? was / now * internal::kMutterLevel / plans[k].level_from : 1.0;
        const double fall = plans[k].level_to / plans[k].level_from;
        const std::size_t fade = std::min<std::size_t>(static_cast<std::size_t>(0.010 * sr), mutter.size() / 2);
        for (std::size_t i = 0; i < mutter.size(); ++i) {
            const double along = static_cast<double>(i) / static_cast<double>(mutter.size());
            double g = gain * (1.0 + (fall - 1.0) * along);
            if (i < fade) {
                g *= static_cast<double>(i) / static_cast<double>(fade);
            } else if (i >= mutter.size() - fade) {
                g *= static_cast<double>(mutter.size() - 1 - i) / static_cast<double>(fade);
            }
            mutter[i] = static_cast<float>(mutter[i] * g);
        }
        if (plans[k].type == "hesitant") {
            // A hesitant filler: the whole run as the voice says it on its own at its own pace,
            // kept as said (only the silence around it, under -60 dBFS, goes: no fade, no fall,
            // no stretch), at the reading's level.
            std::vector<float> said;
            speaker.Infer(ToU32(internal::FillerRun(plans[k].word, plans[k].repetitions).first), pack, pace, &said,
                  nullptr);
            std::size_t f = 0;
            while (f < said.size() && std::abs(said[f]) < 0.001f) {
                ++f;
            }
            std::size_t l = said.size();
            while (l > f && std::abs(said[l - 1]) < 0.001f) {
                --l;
            }
            mutter.assign(said.begin() + static_cast<long>(f), said.begin() + static_cast<long>(l));
            const double level = SpeechLevel(mutter);
            const double g = level > 0.0 && reading > 0.0 ? reading / level : 1.0;
            for (float& v : mutter) {
                v = static_cast<float>(v * g);
            }
        }
        // The sentence's filler out; what is either side of it fades over 5 ms to meet the mutter.
        const std::size_t edge = static_cast<std::size_t>(0.005 * sr);
        for (std::size_t i = 0; i < edge && i < a; ++i) {
            x[a - 1 - i] *= static_cast<float>(i) / static_cast<float>(edge);
        }
        for (std::size_t i = 0; i < edge && b + i < x.size(); ++i) {
            x[b + i] *= static_cast<float>(i) / static_cast<float>(edge);
        }
        x.erase(x.begin() + static_cast<long>(a), x.begin() + static_cast<long>(b));
        x.insert(x.begin() + static_cast<long>(a), mutter.begin(), mutter.end());
        const double at = skip.filler_end;
        const double by = static_cast<double>(mutter.size()) / sr - (static_cast<double>(b - a) / sr);
        for (Word& word : speech->words) {
            if (word.start >= at - 1e-9) {
                word.start += by;
                word.end += by;
            }
        }
        for (std::size_t j = k; j < speech->skips.size(); ++j) {
            for (double* t : SkipTimes(&speech->skips[j])) {
                if (*t >= at - 1e-9) {
                    *t += by;
                }
            }
        }
        skip.filler_end = skip.filler_start + static_cast<double>(mutter.size()) / sr;
        skip.end = std::max(skip.end, skip.filler_end);
    }
}

}  // namespace

double SkipSpeaker::RepetitionSeconds(const std::string& word, const SpeakOptions& options) {
    char key_speed[32];
    std::snprintf(key_speed, sizeof(key_speed), "%.4f", options.speed);
    const std::string key = options.voice + "|" + options.effect + "|" + word + "|" + key_speed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = repetition_seconds_.find(key);
        if (it != repetition_seconds_.end()) {
            return it->second;
        }
    }
    const Speech run = speaker_.SpeakPhonemes(internal::FillerRun(word, 3).first, options);
    constexpr float kSound = 0.01f;
    std::size_t first = 0;
    while (first < run.samples.size() && std::abs(run.samples[first]) < kSound) {
        ++first;
    }
    std::size_t last = run.samples.size();
    while (last > first && std::abs(run.samples[last - 1]) < kSound) {
        --last;
    }
    const double seconds = static_cast<double>(last - first) / run.sample_rate / 3.0;
    std::lock_guard<std::mutex> lock(mutex_);
    repetition_seconds_[key] = seconds;
    return seconds;
}

Speech SkipSpeaker::Say(std::string_view text, const SpeakOptions& options, double* reading) {
    std::vector<SkipPlan> plans;
    const std::string marked = ExpandSkips(text, options.voice, &plans, [&](const std::string& word) {
        // The filler is muttered: one repetition at the mutter's pace for its syllables.
        const double mutter = kMutterSyllableSeconds * FillerSyllables(word);
        return std::max(mutter / 2.0, std::min(RepetitionSeconds(word, options), mutter));
    });
    if (plans.empty()) {
        return SpeakMarked(speaker_, marked, options, reading);
    }
    return SpeakMarked(speaker_, marked, options, reading, plans.size(),
                       [&](const Made& made, double stretch, const auto& skip_words, Speech* speech) {
                           speech->identity.voice += std::string("+skip@") + kSkipRevision;
                           TakeOutSkips(plans, skip_words, speech);
                           PauseInSkips(plans, stretch, speech);
                           MutterFillers(speaker_, made.pack, made.pace, stretch, plans, speech);
                       });
}

}  // namespace tts::internal
