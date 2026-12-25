// The inventory, and how each voice and effect is made.
#ifndef TTS_SRC_VOICES_H_
#define TTS_SRC_VOICES_H_

#include "effects.h"
#include "tts/tts.h"

#include <string>
#include <string_view>
#include <vector>

namespace tts::internal {

struct VoiceFile {
    std::string name;  // the engine's voice file: <voices_dir>/<name>.bin
    double weight = 1.0;
};
struct VoiceRecipe {
    Voice voice;
    std::vector<VoiceFile> files;  // blended by weight
    double pace = 1.0;             // how fast the engine speaks it, before any tape
    std::vector<Step> steps;
};
struct EffectRecipe {
    Effect effect;
    std::vector<Step> steps;
};
/// Throw, naming what there is, for an unknown name.
const VoiceRecipe& RecipeOf(std::string_view voice);
const EffectRecipe& RecipeOfEffect(std::string_view effect);
/// "en-us" or "en-gb" for a voice's accent.
std::string LanguageOf(const Voice& voice);

}  // namespace tts::internal

#endif  // TTS_SRC_VOICES_H_
