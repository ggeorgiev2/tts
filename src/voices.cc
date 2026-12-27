// The voices a caller can ask for, and how each one is made. A caller knows a voice by its name
// here; the engine's voice files, the blend and the effects are this file's business. When a
// voice's sound changes, its revision goes up, so cached speech is made again.
#include "voices.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace tts::internal {
namespace {

// One of the engine's own voices, as it is.
VoiceRecipe Plain(const char* name, const char* file, const char* gender, const char* accent) {
    VoiceRecipe recipe;
    recipe.voice = Voice{name, gender, accent, std::string(accent == std::string("british") ? "British " : "American ") +
                                                   (gender == std::string("male") ? "man" : "woman") + ", as recorded",
                         "1"};
    recipe.files = {{file, 1.0}};
    return recipe;
}

// A deep, steady storyteller for opening and closing lines. Two male voices blended,
// slowed as a tape is (pitch and chest drop together, which sounds less made than a pitch shift
// alone), then a small room, warmth below 150 Hz, less mud at 350 Hz and gentle compression. Its
// pace and pitch were chosen by ear.
VoiceRecipe Narrator() {
    VoiceRecipe recipe;
    recipe.voice = Voice{"narrator", "male", "american", "Deep, slow and steady: a storyteller's voice", "1"};
    recipe.files = {{"am_onyx", 0.5}, {"bm_lewis", 0.5}};
    recipe.pace = 1.06;
    recipe.steps = {
        Tape{0.89},
        Room{0.15},
        HighPass{60.0},
        LowShelf{140.0, 3.0, 0.5},
        Peak{350.0, -2.0, 1.0},
        Compress{-22.0, 2.0, 15.0, 200.0},
        Gain{1.5},  // back to the level of the engine's own voices
        Limit{0.95},
    };
    return recipe;
}

// A deep, firm voice whose consonants stay clear: a trial lawyer's. Two male voices blended and slowed
// as a tape is, less mud at 320 Hz, more of what carries consonants at 3.2 kHz, gentle compression.
// The `deep` effect was tried on single voices for the same part and sounded muffled. Chosen by ear.
VoiceRecipe Counselor() {
    VoiceRecipe recipe;
    recipe.voice = Voice{"counselor", "male", "american", "Deep, firm and clear: a trial lawyer's voice", "1"};
    recipe.files = {{"bm_lewis", 0.65}, {"am_michael", 0.35}};
    recipe.steps = {
        Tape{0.88},
        HighPass{55.0},
        Peak{320.0, -2.5, 1.0},
        Peak{3200.0, 4.0, 0.9},
        Compress{-20.0, 2.2, 8.0, 120.0},
        Gain{1.9},  // back to the level of the engine's own voices
        Limit{0.95},
    };
    return recipe;
}

const std::vector<VoiceRecipe>& Recipes() {
    static const std::vector<VoiceRecipe> recipes = [] {
        std::vector<VoiceRecipe> all = {Narrator(), Counselor()};
        struct Row {
            const char* name;
            const char* file;
            const char* gender;
            const char* accent;
        };
        constexpr Row kPlain[] = {
            {"alloy", "af_alloy", "female", "american"},     {"aoede", "af_aoede", "female", "american"},
            {"bella", "af_bella", "female", "american"},     {"heart", "af_heart", "female", "american"},
            {"jessica", "af_jessica", "female", "american"}, {"kore", "af_kore", "female", "american"},
            {"nicole", "af_nicole", "female", "american"},   {"nova", "af_nova", "female", "american"},
            {"river", "af_river", "female", "american"},     {"sarah", "af_sarah", "female", "american"},
            {"sky", "af_sky", "female", "american"},         {"adam", "am_adam", "male", "american"},
            {"echo", "am_echo", "male", "american"},         {"eric", "am_eric", "male", "american"},
            {"fenrir", "am_fenrir", "male", "american"},     {"liam", "am_liam", "male", "american"},
            {"michael", "am_michael", "male", "american"},   {"onyx", "am_onyx", "male", "american"},
            {"puck", "am_puck", "male", "american"},         {"santa", "am_santa", "male", "american"},
            {"alice", "bf_alice", "female", "british"},      {"emma", "bf_emma", "female", "british"},
            {"isabella", "bf_isabella", "female", "british"}, {"lily", "bf_lily", "female", "british"},
            {"daniel", "bm_daniel", "male", "british"},      {"fable", "bm_fable", "male", "british"},
            {"george", "bm_george", "male", "british"},      {"lewis", "bm_lewis", "male", "british"},
        };
        for (const Row& row : kPlain) {
            all.push_back(Plain(row.name, row.file, row.gender, row.accent));
        }
        return all;
    }();
    return recipes;
}

const std::vector<EffectRecipe>& EffectRecipes() {
    static const std::vector<EffectRecipe> recipes = [] {
        // Lower by a fourth with the formants kept, a little more bass and presence, a bit louder.
        EffectRecipe deep;
        deep.effect = Effect{"deep", "Any voice lower and fuller", "1"};
        deep.steps = {
            Pitch{0.68}, HighPass{80.0}, LowShelf{100.0, 3.5, 0.5}, HighShelf{3500.0, 0.5, 1.0},
            Gain{1.1},   Limit{0.93},
        };
        return std::vector<EffectRecipe>{deep};
    }();
    return recipes;
}

}  // namespace

const VoiceRecipe& RecipeOf(std::string_view voice) {
    std::string known;
    for (const VoiceRecipe& recipe : Recipes()) {
        if (recipe.voice.name == voice) {
            return recipe;
        }
        known += (known.empty() ? "" : ", ") + recipe.voice.name;
    }
    if (voice.empty()) {
        throw std::runtime_error("no voice given; the voices are: " + known);
    }
    throw std::runtime_error("unknown voice \"" + std::string(voice) + "\"; the voices are: " + known);
}

const EffectRecipe& RecipeOfEffect(std::string_view effect) {
    std::string known;
    for (const EffectRecipe& recipe : EffectRecipes()) {
        if (recipe.effect.name == effect) {
            return recipe;
        }
        known += (known.empty() ? "" : ", ") + recipe.effect.name;
    }
    throw std::runtime_error("unknown effect \"" + std::string(effect) + "\"; the effects are: " + known);
}

std::string LanguageOf(const Voice& voice) { return voice.accent == "british" ? "en-gb" : "en-us"; }

}  // namespace tts::internal

namespace tts {

const std::vector<Voice>& Voices() {
    static const std::vector<Voice> voices = [] {
        std::vector<Voice> all;
        for (const internal::VoiceRecipe& recipe : internal::Recipes()) {
            all.push_back(recipe.voice);
        }
        return all;
    }();
    return voices;
}

const Voice* FindVoice(std::string_view name) {
    for (const Voice& voice : Voices()) {
        if (voice.name == name) {
            return &voice;
        }
    }
    return nullptr;
}

const std::vector<Effect>& Effects() {
    static const std::vector<Effect> effects = [] {
        std::vector<Effect> all;
        for (const internal::EffectRecipe& recipe : internal::EffectRecipes()) {
            all.push_back(recipe.effect);
        }
        return all;
    }();
    return effects;
}

double DefaultLikeShare(std::string_view voice, std::string_view like) {
  const Voice *reader = FindVoice(voice);
  const Voice *played = FindVoice(like);
  if (reader == nullptr || played == nullptr) {
    throw std::runtime_error("no voice named `" +
                             std::string(reader == nullptr ? voice : like) +
                             "`");
  }
  return reader->gender == played->gender ? kLikeShareSameSex
                                          : kLikeShareOtherSex;
}

}  // namespace tts
