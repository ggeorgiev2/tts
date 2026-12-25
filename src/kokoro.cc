// The Kokoro engine: Kokoro-82M v1.0 as ONNX, run by ONNX Runtime.
//
// What the Python `kokoro` package does around the model is ported here: one inference per chunk
// of at most 510 phonemes, the voice's style row chosen by the chunk's length, voice files blended by
// weight, and word times read from the model's own token durations (no alignment model).
#include "internal.h"
#include "mark_tags.h"
#include "skip_tags.h"

// The ONNX Runtime API is taken from the shared library by name at run time, not through the
// linker: a program that also holds another ONNX Runtime (a static one inside some other library)
// would otherwise hand this code that one's API, of another version.
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#undef ORT_API_MANUAL_INIT

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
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

// How loud speech is: the RMS of its 20 ms frames that carry sound (louder than a tenth of the
// loudest), so pauses do not count.
double SpeechLevel(const std::vector<float>& samples) {
    constexpr std::size_t kFrame = 480;
    std::vector<double> frames;
    for (std::size_t at = 0; at + kFrame <= samples.size(); at += kFrame) {
        double sum = 0.0;
        for (std::size_t i = at; i < at + kFrame; ++i) {
            sum += static_cast<double>(samples[i]) * samples[i];
        }
        frames.push_back(sum / kFrame);
    }
    if (frames.empty()) {
        return 0.0;
    }
    const double loudest = *std::max_element(frames.begin(), frames.end());
    double sum = 0.0;
    std::size_t n = 0;
    for (double energy : frames) {
        if (energy >= loudest * 0.01) {  // a tenth in amplitude
            sum += energy;
            ++n;
        }
    }
    return n > 0 ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
}

constexpr int kStyle = 256;        // floats in one style row
constexpr int kMaxPhonemes = 510;  // the model's context, less the two end tokens

struct VocabEntry {
    char32_t code;
    int id;
};
constexpr VocabEntry kVocab[] = {
#include "kokoro_vocab.inc"

};

// The shared library's own API, found in the library itself (see ORT_API_MANUAL_INIT above).
const OrtApiBase* OrtBase() {
    static const OrtApiBase* const base = [] {
        void* library = nullptr;
#if defined(__APPLE__)
        constexpr const char* kOrtNames[] = {"@rpath/libonnxruntime.1.dylib", "libonnxruntime.1.dylib"};
        constexpr const char* kOrtMissing = "ONNX Runtime library not found: libonnxruntime.1.dylib";
#else
        constexpr const char* kOrtNames[] = {"libonnxruntime.so.1", "libonnxruntime.so"};
        constexpr const char* kOrtMissing = "ONNX Runtime library not found: libonnxruntime.so.1";
#endif
        for (const char* name : kOrtNames) {
            library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (library != nullptr) {
                break;
            }
        }
        if (library == nullptr) {
            throw std::runtime_error(kOrtMissing);
        }
        using GetBase = const OrtApiBase* (*)();
        const auto get = reinterpret_cast<GetBase>(dlsym(library, "OrtGetApiBase"));
        if (get == nullptr) {
            throw std::runtime_error("ONNX Runtime library has no OrtGetApiBase");
        }
        const OrtApiBase* found = get();
        const OrtApi* api = found->GetApi(ORT_API_VERSION);
        if (api == nullptr) {
            throw std::runtime_error(std::string("ONNX Runtime is too old: ") + found->GetVersionString());
        }
        Ort::InitApi(api);
        return found;
    }();
    return base;
}

bool HasLetterOrDigit(const std::string& text) { return internal::IsWordText(text); }

class Kokoro : public Synthesizer {
   public:
    explicit Kokoro(const SynthesizerOptions& options)
        : options_(options) {
        if (options_.model_path.empty() || !std::filesystem::is_regular_file(options_.model_path)) {
            throw std::runtime_error("Kokoro model file not found: " + options_.model_path);
        }
        for (const VocabEntry& entry : kVocab) {
            vocab_[entry.code] = entry.id;
        }
        threads_ = options_.threads > 0
                       ? options_.threads
                       : std::max(1, std::min(4, static_cast<int>(std::thread::hardware_concurrency())));
        identity_.engine = "kokoro";
        const OrtApiBase* base = OrtBase();
        identity_.engine_version = std::string("onnxruntime ") + base->GetVersionString();
        env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_ERROR, "tts");
        identity_.model = std::filesystem::path(options_.model_path).filename().string();
        if (options_.verify_model) {
            identity_.model_sha256 = Sha256File(options_.model_path);
        }
        identity_.settings = "backend=cpu threads=" + std::to_string(threads_);

        Ort::SessionOptions session_options;
        session_options.SetIntraOpNumThreads(threads_);
        session_options.SetInterOpNumThreads(1);
        // The arena keeps every buffer it ever took, and grows with each longer sentence: 1 GB held
        // after a few lines, against 0.4 GB without it. The samples are the same either way.
        session_options.DisableCpuMemArena();
        session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        session_ = std::make_unique<Ort::Session>(*env_, options_.model_path.c_str(), session_options);
    }

    Identity GetIdentity() const override { return identity_; }

    Speech Speak(std::string_view given, const SpeakOptions& options) override {
        Speech speech = SpeakParts(given, options);
        TrimEdges(&speech);
        return speech;
    }

    // The engine leaves silence before the first sound (about 0.3 s) and after the last (up to
    // 0.9 s): it goes, keeping 50 ms each side. A sound is over when it has faded below -55 dBFS,
    // so a quiet last sound such as the "s" of "Yes" is kept whole, and the engine's noise floor
    // (about -65 dBFS) is not taken for speech. The model's word times only guard it: they run up
    // to 0.2 s past the last sound, so they do not place the cut, but a first or last word (or
    // skip) that is all quieter than that is kept by its times. Every time moves with the front cut.
    static void TrimEdges(Speech* speech) {
        std::vector<float>& x = speech->samples;
        if (x.empty() || speech->sample_rate <= 0) {
            return;
        }
        const double sr = speech->sample_rate;
        constexpr double kFaded = 0.00178;  // -55 dBFS
        const auto window = static_cast<std::size_t>(0.01 * sr);
        double said_from = -1.0;
        double said_to = 0.0;
        for (std::size_t at = 0; at < x.size(); at += window) {
            const std::size_t end = std::min(x.size(), at + window);
            double sum = 0.0;
            for (std::size_t i = at; i < end; ++i) {
                sum += static_cast<double>(x[i]) * x[i];
            }
            if (std::sqrt(sum / static_cast<double>(end - at)) >= kFaded) {
                if (said_from < 0.0) {
                    said_from = static_cast<double>(at) / sr;
                }
                said_to = static_cast<double>(end) / sr;
            }
        }
        if (said_from < 0.0) {
            return;
        }
        const auto keep = [&](double start, double end) {
            if (end <= said_from) {
                said_from = start;
            }
            if (start >= said_to) {
                said_to = end;
            }
        };
        if (!speech->words.empty()) {
            keep(speech->words.front().start, speech->words.front().end);
            keep(speech->words.back().start, speech->words.back().end);
        }
        for (const Skip& skip : speech->skips) {
            keep(skip.start, skip.end);
        }
        constexpr double kPad = 0.05;
        const auto from = static_cast<std::size_t>(std::max(0.0, std::floor((said_from - kPad) * sr)));
        const auto to = std::min(x.size(), static_cast<std::size_t>(std::ceil((said_to + kPad) * sr)));
        if (from >= to) {
            return;
        }
        x = std::vector<float>(x.begin() + static_cast<long>(from), x.begin() + static_cast<long>(to));
        const double cut = static_cast<double>(from) / sr;
        const double length = speech->Seconds();
        for (Word& word : speech->words) {
            word.start = std::clamp(word.start - cut, 0.0, length);
            word.end = std::clamp(word.end - cut, word.start, length);
        }
        for (Skip& skip : speech->skips) {
            for (double* t : SkipTimes(&skip)) {
                *t = std::clamp(*t - cut, 0.0, length);
            }
        }
    }

    Speech SpeakParts(std::string_view given, const SpeakOptions& options) {
        // `skip` on a <level> is the library's own, written when it expands a <skip>.
        for (const internal::MarkTag& tag : internal::FindMarkTags(given)) {
            if (tag.kind == "level" && tag.attributes.count("skip") != 0) {
                throw std::runtime_error("<level skip=...> is written by the library for a <skip>: give a <skip>");
            }
        }
        // Each skip learns its place in the whole text before the text is split into voices.
        const std::string text = internal::PlaceSkips(given);
        const std::vector<VoicePart> parts = SplitVoiceParts(text, options);
        // Voice tags around nothing (or only spaces) say nothing, as an empty text does.
        if (parts.empty()) {
            return SpeakOne("", options);
        }
        if (parts.size() == 1 && parts[0].text == text) {
            return SpeakOne(text, options);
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
            spoken.push_back(SpeakOne(parts[i].text, parts[i].options, &reading[i]));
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

    // One voice part. Its skips are said in the reader's own voice: when the part plays another
    // person (`like`), it is said again in the plain voice and that voice's skips replace the
    // blend's, so a skip's samples are the plain voice's. `reading` (optional): see SpeakMarked.
    Speech SpeakOne(std::string_view text, const SpeakOptions& options, double* reading = nullptr) {
        std::vector<internal::SkipPlan> plans;
        const SpeakOptions& own_voice = options;
        const std::string marked = internal::ExpandSkips(
            text, options.voice, &plans, [&](const std::string& word) {
                // The filler is muttered: one repetition at the mutter's pace for its syllables.
                const double mutter = internal::kMutterSyllableSeconds * internal::FillerSyllables(word);
                return std::max(mutter / 2.0, std::min(RepetitionSeconds(word, own_voice), mutter));
            });
        return SpeakMarked(marked, plans, options, reading);
    }

    // One repetition of a filler in this voice: the voice says three, alone, and the sounding part
    // is divided by three. Kept per voice, word and speed.
    double RepetitionSeconds(const std::string& word, const SpeakOptions& options) {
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
        const Speech run = SpeakPhonemes(internal::FillerRun(word, 3).first, options);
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

    static std::vector<double*> SkipTimes(Skip* skip) {
        return {&skip->start,       &skip->end,         &skip->pause_before_start, &skip->pause_before_end,
                &skip->hesitation_start, &skip->hesitation_end, &skip->pause_start, &skip->pause_end,
                &skip->filler_start, &skip->filler_end};
    }

    // `reading` (optional) is set to how loud the voice would be without the caller's <level> marks,
    // so parts are matched by their voices and a level stays heard; 0 when the text has none.
    Speech SpeakMarked(const std::string& marked, const std::vector<internal::SkipPlan>& plans,
                       const SpeakOptions& options, double* reading = nullptr) {
        const Made made = Make(options);
        G2p& g2p = G2pFor(LanguageOf(made.voice->voice));
        Speech speech;
        speech.identity = made.identity;
        const std::vector<float>& pack = made.pack;
        // The marks change the sound once the whole text is said: the voice never sees them.
        std::vector<internal::Mark> marks;
        const std::string all = internal::WithoutMarkTags(marked, &marks);
        // A paragraph at a time, as the Python pipeline does (it splits on line breaks).
        std::size_t at = 0;
        while (at <= all.size()) {
            std::size_t end = all.find('\n', at);
            if (end == std::string::npos) {
                end = all.size();
            }
            const std::string paragraph = all.substr(at, end - at);
            at = end + 1;
            if (paragraph.find_first_not_of(" \t\r") == std::string::npos) {
                continue;
            }
            const std::vector<G2pToken> tokens = g2p.Run(paragraph);
            std::string unknown;
            for (const G2pToken& token : tokens) {
                if (token.source == "unknown") {
                    unknown += (unknown.empty() ? "" : ", ") + token.text;
                }
            }
            if (!unknown.empty()) {
                // Better to stop than to leave a word out of the audio without a sound.
                throw std::runtime_error("no pronunciation for: " + unknown +
                                         " (give espeak-ng, or phonemes in the text: [word](/.../))");
            }
            for (const Chunk& chunk : SplitChunks(tokens)) {
                if (chunk.phonemes.empty()) {
                    continue;
                }
                const double offset = speech.Seconds();
                std::vector<long> durations;
                Infer(chunk.phonemes, pack, made.pace, &speech.samples, &durations);
                const auto times = JoinTimestamps(chunk.tokens, durations);
                for (std::size_t i = 0; i < chunk.tokens.size(); ++i) {
                    if (times[i].first >= 0 && HasLetterOrDigit(chunk.tokens[i].text)) {
                        speech.words.push_back(
                            Word{chunk.tokens[i].text, offset + times[i].first, offset + times[i].second});
                    }
                }
                if (!speech.phonemes.empty()) {
                    speech.phonemes += "\n";
                }
                speech.phonemes += ToUtf8(chunk.phonemes);
            }
        }
        if (marks.empty()) {
            Finish(made, &speech);
            return speech;
        }
        speech.identity.voice += std::string("+marks@") + kMarksRevision;
        if (!plans.empty()) {
            speech.identity.voice += std::string("+skip@") + kSkipRevision;
        }
        const bool levelled = std::any_of(marks.begin(), marks.end(), [](const internal::Mark& mark) {
            return mark.kind == "level" && mark.attributes.count("skip") == 0;
        });
        const double before = levelled ? SpeechLevel(speech.samples) : 0.0;
        // A voice's tape stretches what is done here: a length in the text is one in the finished clip.
        const double stretch = PaceOf(made.steps);
        std::vector<std::pair<std::size_t, std::size_t>> skip_words(plans.size(), {0, 0});
        ApplyMarks(g2p, all, marks, stretch, &speech, &skip_words);
        TakeOutSkips(plans, skip_words, &speech);
        PauseInSkips(plans, stretch, &speech);
        MutterFillers(made.pack, made.pace, stretch, plans, &speech);
        const double after = levelled ? SpeechLevel(speech.samples) : 0.0;
        Finish(made, &speech);
        if (reading != nullptr && levelled) {
            // What the voice's own steps and effect did to the loudness still counts.
            *reading = after > 0.0 ? before * SpeechLevel(speech.samples) / after : before;
        }
        // A level above 1 may pass full scale: brought under it as the voices' own limiter does.
        if (std::any_of(speech.samples.begin(), speech.samples.end(), [](float s) { return std::abs(s) > 1.0f; })) {
            ApplySteps({Limit{0.99}}, speech.sample_rate, &speech.samples);
        }
        return speech;
    }

    // Each skip's said words (hesitation and filler) leave `words` for a Skip with their times;
    // its hold leaves `holds`.
    static void TakeOutSkips(const std::vector<internal::SkipPlan>& plans,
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

    // The silences around each hesitation that asks for them: before it (the reader stops) and
    // after it (before the filler). The voice runs the words together, so each cut is the quietest
    // 10 ms within 60 ms of the join, faded 10 ms each side; everything after it moves later.
    static void PauseInSkips(const std::vector<internal::SkipPlan>& plans, double stretch, Speech* speech) {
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
    void MutterFillers(const std::vector<float>& pack, double pace, double stretch,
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
            Infer(phonemes, pack, pace, &fast, nullptr);
            const auto [f0, l0] = sounding(fast);
            const double one = syllable(fast, f0, l0);
            // The voice does not follow its pace exactly: said again, measured, and corrected twice.
            double speed = std::clamp(one / aim, 0.5, 2.0);
            for (int pass = 0; pass < 3; ++pass) {
                fast.clear();
                Infer(phonemes, pack, pace * speed, &fast, nullptr);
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
                Infer(ToU32(internal::FillerRun(plans[k].word, plans[k].repetitions).first), pack, pace, &said,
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

    // `seconds` of silence near `join`; the times after the cut move. Returns (cut, seconds).
    static std::pair<double, double> Silence(double join, double seconds, std::size_t from_skip, Speech* speech) {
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

    Speech SpeakPhonemes(std::string_view phonemes, const SpeakOptions& options) override {
        const std::u32string ps = ToU32(phonemes);
        if (ps.size() > kMaxPhonemes) {
            throw std::runtime_error("too many phonemes: " + std::to_string(ps.size()) + " > 510");
        }
        const Made made = Make(options);
        Speech speech;
        speech.identity = made.identity;
        speech.phonemes = std::string(phonemes);
        if (!ps.empty()) {
            Infer(ps, made.pack, made.pace, &speech.samples, nullptr);
        }
        Finish(made, &speech);
        return speech;
    }

   private:
    // The words the engine reports for `text`: its tokens with a letter or digit, a paragraph at
    // a time, as SpeakOne says them.
    static std::vector<std::string> WordsOf(G2p& g2p, const std::string& text) {
        std::vector<std::string> words;
        std::size_t at = 0;
        while (at <= text.size()) {
            std::size_t end = text.find('\n', at);
            if (end == std::string::npos) {
                end = text.size();
            }
            const std::string paragraph = text.substr(at, end - at);
            at = end + 1;
            if (paragraph.find_first_not_of(" \t\r") == std::string::npos) {
                continue;
            }
            for (const G2pToken& token : g2p.Run(paragraph)) {
                if (HasLetterOrDigit(token.text)) {
                    words.push_back(token.text);
                }
            }
        }
        return words;
    }

    static double Number(const internal::Mark& mark, const std::string& key, double lo, double hi) {
        const auto it = mark.attributes.find(key);
        if (it == mark.attributes.end()) {
            throw std::runtime_error("<" + mark.kind + "> needs " + key + "=\"...\"");
        }
        std::size_t used = 0;
        double value = 0.0;
        try {
            value = std::stod(it->second, &used);
        } catch (const std::exception&) {
            used = 0;
        }
        if (used != it->second.size() || !(value >= lo && value <= hi)) {
            throw std::runtime_error("<" + mark.kind + "> " + key + "=\"" + it->second + "\": give a number from " +
                                     std::to_string(lo) + " to " + std::to_string(hi));
        }
        return value;
    }

    // Holds first, last word first (so a hold does not move the words of the ones before it),
    // then levels over the words' times as they now are.
    static void ApplyMarks(G2p& g2p, const std::string& text, const std::vector<internal::Mark>& marks,
                           double stretch, Speech* speech, std::vector<std::pair<std::size_t, std::size_t>>* skip_words) {
        struct Span {
            const internal::Mark* mark;
            std::size_t first;
            std::size_t last;
        };
        std::vector<Span> spans;
        for (const internal::Mark& mark : marks) {
            const std::vector<std::string> before = WordsOf(g2p, text.substr(0, mark.begin));
            const std::vector<std::string> inside = WordsOf(g2p, text.substr(mark.begin, mark.end - mark.begin));
            if (inside.empty()) {
                throw std::runtime_error("a <" + mark.kind + "> with no word in it");
            }
            if (mark.kind == "hold" && inside.size() != 1) {
                throw std::runtime_error("a <hold> holds one word, not " + std::to_string(inside.size()) + ": " +
                                         text.substr(mark.begin, mark.end - mark.begin));
            }
            const std::size_t first = before.size();
            const std::size_t last = first + inside.size() - 1;
            if (last >= speech->words.size() || speech->words[first].text != inside.front() ||
                speech->words[last].text != inside.back()) {
                throw std::runtime_error("a <" + mark.kind + "> on words the voice did not say as written: " +
                                         text.substr(mark.begin, mark.end - mark.begin));
            }
            spans.push_back(Span{&mark, first, last});
        }
        std::vector<const Span*> holds;
        for (const Span& span : spans) {
            if (span.mark->kind == "hold") {
                holds.push_back(&span);
            }
        }
        std::sort(holds.begin(), holds.end(), [](const Span* p, const Span* q) { return p->first > q->first; });
        for (const Span* span : holds) {
            const double seconds = Number(*span->mark, "seconds", 0.0, 10.0) / stretch;
            const double most = span->mark->attributes.count("most") ? Number(*span->mark, "most", 1.0, kMaxHoldFactor)
                                                                      : kMaxHoldFactor;
            Word& word = speech->words[span->first];
            const internal::HeldSound held =
                internal::HoldSound(&speech->samples, speech->sample_rate, word.start, word.end, seconds,
                                    static_cast<std::uint32_t>(span->first) * 2654435761u + 12345u, most);
            word.end += held.added_seconds;
            for (std::size_t j = span->first + 1; j < speech->words.size(); ++j) {
                speech->words[j].start += held.added_seconds;
                speech->words[j].end += held.added_seconds;
            }
            speech->holds.insert(speech->holds.begin(), Hold{span->first, word.text, held.own_seconds, held.seconds,
                                                             held.factor, held.clamped});
        }
        for (const Span& span : spans) {
            if (span.mark->kind != "level") {
                continue;
            }
            const double from = Number(*span.mark, "from", 0.0, 4.0);
            const double to = span.mark->attributes.count("to") ? Number(*span.mark, "to", 0.0, 4.0) : from;
            if (span.mark->attributes.count("skip")) {
                const auto k = static_cast<std::size_t>(Number(*span.mark, "skip", 0.0, 1e6));
                if (k < skip_words->size()) {
                    (*skip_words)[k] = {span.first, span.last};
                }
            }
            internal::ChangeLevel(&speech->samples, speech->sample_rate, speech->words[span.first].start,
                                  speech->words[span.last].end, from, to);
        }
    }

    // A voice of the inventory, ready to speak: its blended style, the engine's pace and the
    // steps to run on the samples afterwards (the voice's own, then the effect's).
    struct Made {
        const VoiceRecipe* voice = nullptr;
        std::vector<float> pack;
        double pace = 1.0;
        std::vector<Step> steps;
        Identity identity;
    };

    Made Make(const SpeakOptions& options) {
        if (!(options.speed > 0.0) || !std::isfinite(options.speed)) {
            throw std::runtime_error("speed must be positive");
        }
        Made made;
        made.voice = &RecipeOf(options.voice);
        made.pack = Blend(made.voice->files);
        if (!options.like.empty()) {
            // The voice playing another person: `like_share` of that person's voice mixed in.
            const double share_of_like = options.like_share == 0.0
                                             ? DefaultLikeShare(made.voice->voice.name, options.like)
                                             : options.like_share;
            if (!(share_of_like > 0.0 && share_of_like < 1.0)) {
                throw std::runtime_error("like_share must be between 0 and 1, not " +
                                         std::to_string(options.like_share));
            }
            const std::vector<float> like = Blend(RecipeOf(options.like).files);
            if (like.size() != made.pack.size()) {
                throw std::runtime_error("voice files of different sizes cannot be blended");
            }
            const auto share = static_cast<float>(share_of_like);
            for (std::size_t i = 0; i < like.size(); ++i) {
                made.pack[i] = made.pack[i] * (1.0f - share) + like[i] * share;
            }
        }
        made.steps = made.voice->steps;
        made.identity = identity_;
        made.identity.voice = made.voice->voice.name + "@" + made.voice->voice.revision;
        if (!options.like.empty()) {
            const Voice& like = RecipeOf(options.like).voice;
            char share[16];
            std::snprintf(share, sizeof(share), "%g",
                          options.like_share == 0.0 ? DefaultLikeShare(made.voice->voice.name, options.like)
                                                    : options.like_share);
            made.identity.voice += "~" + like.name + "@" + like.revision + ":" + share;
        }
        if (!options.effect.empty()) {
            const EffectRecipe& effect = RecipeOfEffect(options.effect);
            made.steps.insert(made.steps.end(), effect.steps.begin(), effect.steps.end());
            made.identity.voice += "+" + effect.effect.name + "@" + effect.effect.revision;
        }
        made.pace = options.speed * made.voice->pace * PaceOf(made.steps);
        return made;
    }

    static void Finish(const Made& made, Speech* speech) {
        if (made.steps.empty() || speech->samples.empty()) {
            return;
        }
        const double times = ApplySteps(made.steps, speech->sample_rate, &speech->samples);
        for (Word& word : speech->words) {
            word.start *= times;
            word.end *= times;
        }
        for (Hold& hold : speech->holds) {
            hold.own_seconds *= times;
            hold.seconds *= times;
        }
        for (Skip& skip : speech->skips) {
            for (double* t : SkipTimes(&skip)) {
                *t *= times;
            }
            skip.own_seconds *= times;
            skip.seconds *= times;
        }
    }

    G2p& G2pFor(const std::string& language) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = g2p_.find(language);
        if (it == g2p_.end()) {
            PhonemizerOptions options;
            options.language = language;
            options.dictionaries_dir = options_.dictionaries_dir;
            options.espeak_library = options_.espeak_library;
            options.espeak_data = options_.espeak_data;
            it = g2p_.emplace(language, MakeEnglishG2p(options)).first;
        }
        return *it->second;
    }

    // A voice file is rows of 256 floats: row n is the style for a chunk of n + 1 phonemes.
    const std::vector<float>& Pack(const std::string& name) {
        auto it = packs_.find(name);
        if (it != packs_.end()) {
            return it->second;
        }
        const std::string path = (std::filesystem::path(options_.voices_dir) / (name + ".bin")).string();
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            throw std::runtime_error("voice file not found: " + path);
        }
        const std::streamsize bytes = in.tellg();
        if (bytes <= 0 || bytes % (kStyle * sizeof(float)) != 0) {
            throw std::runtime_error("voice file has an unexpected size: " + path);
        }
        std::vector<float> pack(static_cast<std::size_t>(bytes) / sizeof(float));
        in.seekg(0);
        in.read(reinterpret_cast<char*>(pack.data()), bytes);
        return packs_.emplace(name, std::move(pack)).first->second;
    }

    std::vector<float> Blend(const std::vector<VoiceFile>& files) {
        std::lock_guard<std::mutex> lock(mutex_);
        double total = 0.0;
        for (const VoiceFile& file : files) {
            total += file.weight;
        }
        std::vector<float> out;
        for (const VoiceFile& file : files) {
            const std::vector<float>& pack = Pack(file.name);
            if (out.empty()) {
                out.assign(pack.size(), 0.0f);
            } else if (out.size() != pack.size()) {
                throw std::runtime_error("voice files of different sizes cannot be blended");
            }
            // The same arithmetic as the Python code: pack * (weight / total), summed in order.
            const float scale = static_cast<float>(file.weight / total);
            for (std::size_t i = 0; i < pack.size(); ++i) {
                out[i] += pack[i] * scale;
            }
        }
        return out;
    }

    void Infer(const std::u32string& phonemes, const std::vector<float>& pack, double speed,
               std::vector<float>* samples, std::vector<long>* durations) {
        std::vector<std::int64_t> ids;
        ids.push_back(0);
        for (char32_t c : phonemes) {
            const auto it = vocab_.find(c);
            if (it != vocab_.end()) {
                ids.push_back(it->second);  // a character the model does not know is skipped
            }
        }
        ids.push_back(0);
        const std::size_t rows = pack.size() / kStyle;
        const std::size_t row = std::min(rows - 1, phonemes.size() - 1);
        std::array<float, kStyle> style{};
        std::copy_n(pack.begin() + static_cast<std::ptrdiff_t>(row * kStyle), kStyle, style.begin());
        std::array<float, 1> speed_value{static_cast<float>(speed)};

        const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const std::array<std::int64_t, 2> ids_shape{1, static_cast<std::int64_t>(ids.size())};
        const std::array<std::int64_t, 2> style_shape{1, kStyle};
        const std::array<std::int64_t, 1> speed_shape{1};
        std::array<Ort::Value, 3> inputs{
            Ort::Value::CreateTensor<std::int64_t>(memory, ids.data(), ids.size(), ids_shape.data(), 2),
            Ort::Value::CreateTensor<float>(memory, style.data(), style.size(), style_shape.data(), 2),
            Ort::Value::CreateTensor<float>(memory, speed_value.data(), 1, speed_shape.data(), 1)};
        const char* const input_names[] = {"input_ids", "style", "speed"};
        const char* const output_names[] = {"waveform", "durations"};
        std::lock_guard<std::mutex> lock(run_mutex_);
        std::vector<Ort::Value> outputs =
            session_->Run(Ort::RunOptions{nullptr}, input_names, inputs.data(), inputs.size(), output_names, 2);
        {
            const auto info = outputs[0].GetTensorTypeAndShapeInfo();
            const float* data = outputs[0].GetTensorData<float>();
            samples->insert(samples->end(), data, data + info.GetElementCount());
        }
        if (durations != nullptr) {
            const auto info = outputs[1].GetTensorTypeAndShapeInfo();
            const std::size_t count = info.GetElementCount();
            durations->clear();
            if (info.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
                const std::int64_t* data = outputs[1].GetTensorData<std::int64_t>();
                durations->assign(data, data + count);
            } else {
                const float* data = outputs[1].GetTensorData<float>();
                for (std::size_t i = 0; i < count; ++i) {
                    durations->push_back(std::lround(data[i]));
                }
            }
        }
    }

    SynthesizerOptions options_;
    Identity identity_;
    int threads_ = 1;
    std::unique_ptr<Ort::Env> env_;
    std::unique_ptr<Ort::Session> session_;
    std::unordered_map<char32_t, int> vocab_;
    std::mutex mutex_;      // voices and phonemizers
    std::mutex run_mutex_;  // one inference at a time
    std::map<std::string, std::vector<float>> packs_;
    std::map<std::string, double> repetition_seconds_;
    std::map<std::string, std::unique_ptr<G2p>> g2p_;
};

}  // namespace

std::unique_ptr<Synthesizer> MakeKokoro(const SynthesizerOptions& options) {
    return std::make_unique<Kokoro>(options);
}

}  // namespace tts::internal
