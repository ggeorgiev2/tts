#include "speaker.h"

#include "effects.h"
#include "skip_times.h"
#include "utf.h"
#include "word_text.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace tts::internal {

Speaker::Speaker(const SynthesizerOptions& options) : options_(options), model_(options) {}

Made Speaker::Make(const SpeakOptions& options) {
    if (!(options.speed > 0.0) || !std::isfinite(options.speed)) {
        throw std::runtime_error("speed must be positive");
    }
    Made made;
    made.voice = &RecipeOf(options.voice);
    made.pack = model_.Blend(made.voice->files);
    if (!options.like.empty()) {
        // The voice playing another person: `like_share` of that person's voice mixed in.
        const double share_of_like = options.like_share == 0.0
                                         ? DefaultLikeShare(made.voice->voice.name, options.like)
                                         : options.like_share;
        if (!(share_of_like > 0.0 && share_of_like < 1.0)) {
            throw std::runtime_error("like_share must be between 0 and 1, not " +
                                     std::to_string(options.like_share));
        }
        const std::vector<float> like = model_.Blend(RecipeOf(options.like).files);
        if (like.size() != made.pack.size()) {
            throw std::runtime_error("voice files of different sizes cannot be blended");
        }
        const auto share = static_cast<float>(share_of_like);
        for (std::size_t i = 0; i < like.size(); ++i) {
            made.pack[i] = made.pack[i] * (1.0f - share) + like[i] * share;
        }
    }
    made.steps = made.voice->steps;
    made.identity = model_.GetIdentity();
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

void Speaker::Finish(const Made& made, Speech* speech) {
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

G2p& Speaker::G2pFor(const Made& made) {
    const std::string language = LanguageOf(made.voice->voice);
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

Speech Speaker::Read(const std::string& text, const Made& made) {
    G2p& g2p = G2pFor(made);
    const std::vector<float>& pack = made.pack;
    Speech speech;
    speech.identity = made.identity;
    // A paragraph at a time, as the Python pipeline does (it splits on line breaks).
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
            model_.Infer(chunk.phonemes, pack, made.pace, &speech.samples, &durations);
            const auto times = JoinTimestamps(chunk.tokens, durations);
            for (std::size_t i = 0; i < chunk.tokens.size(); ++i) {
                if (times[i].first >= 0 && IsWordText(chunk.tokens[i].text)) {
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
    return speech;
}

Speech Speaker::Say(std::string_view text, const SpeakOptions& options) {
    const Made made = Make(options);
    Speech speech = Read(std::string(text), made);
    Finish(made, &speech);
    return speech;
}

Speech Speaker::SpeakPhonemes(std::string_view phonemes, const SpeakOptions& options) {
    const std::u32string ps = ToU32(phonemes);
    if (ps.size() > kMaxPhonemes) {
        throw std::runtime_error("too many phonemes: " + std::to_string(ps.size()) + " > 510");
    }
    const Made made = Make(options);
    Speech speech;
    speech.identity = made.identity;
    speech.phonemes = std::string(phonemes);
    if (!ps.empty()) {
        model_.Infer(ps, made.pack, made.pace, &speech.samples, nullptr);
    }
    Finish(made, &speech);
    return speech;
}

}  // namespace tts::internal
