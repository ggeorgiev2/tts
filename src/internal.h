// Internals shared by the library's sources and its tests. Not part of the interface.
#ifndef TTS_SRC_INTERNAL_H_
#define TTS_SRC_INTERNAL_H_

#include "tts/tts.h"

#include <memory>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace tts::internal {

// --- utf.cc ---
std::u32string ToU32(std::string_view utf8);
std::string ToUtf8(std::u32string_view text);

// --- numbers.cc: numbers in words, as num2words writes them ---
std::string NumberWords(long n);  // 123 -> "one hundred and twenty-three"
std::string Ordinal(long n);      // 21 -> "twenty-first"
std::string Year(long n);         // 1999 -> "nineteen ninety-nine"

// --- espeak.cc: the optional fallback, loaded with dlopen ---
class Espeak {
   public:
    virtual ~Espeak() = default;
    /// espeak-ng's IPA for the text with "^" as the tie between the letters of one sound.
    virtual std::string Ipa(const std::string& text, bool british) = 0;
};
/// Null when no library path is given. Throws when the library or its data cannot be loaded.
std::unique_ptr<Espeak> LoadEspeak(const std::string& library, const std::string& data);

// --- g2p_en.cc ---
/// One piece of text with its phonemes in code points, and whether a pronunciation was found.
struct G2pToken {
    std::string text;
    std::u32string phonemes;
    bool has_phonemes = false;
    bool space_after = false;
    std::string source;
};
/// Chunks of at most 510 phonemes, split where a sentence or clause ends (Kokoro's limit).
struct Chunk {
    std::u32string phonemes;
    std::vector<G2pToken> tokens;
};
std::vector<Chunk> SplitChunks(const std::vector<G2pToken>& tokens);
/// Word times from the model's durations for one chunk's tokens (Kokoro's join_timestamps).
/// Returns {start, end} per token; negative for a token that got none.
std::vector<std::pair<double, double>> JoinTimestamps(const std::vector<G2pToken>& tokens,
                                                      const std::vector<long>& durations);

class G2p {
   public:
    virtual ~G2p() = default;
    virtual std::vector<G2pToken> Run(std::string_view text) = 0;
};
std::unique_ptr<G2p> MakeEnglishG2p(const PhonemizerOptions& options);

// --- effects.cc: what is done to the engine's samples to make a voice or an effect ---
/// Played at this rate: below 1, lower and slower, as a tape run slow. The engine speaks 1 / rate
/// faster first (PaceOf), so the length stays and only the pitch and the body of the voice drop.
struct Tape { double rate = 1.0; };
/// The pitch times this ratio with the length and the formants kept (Rubber Band).
struct Pitch { double ratio = 1.0; };
struct HighPass { double hz = 0.0; };
/// Biquad shelves and a peak (the Audio EQ Cookbook's), gain in dB, width as Q.
struct LowShelf { double hz = 0.0, db = 0.0, q = 0.5; };
struct HighShelf { double hz = 0.0, db = 0.0, q = 0.5; };
struct Peak { double hz = 0.0, db = 0.0, q = 1.0; };
/// A compressor on the signal's mean square, with a soft knee of 9 dB (as ffmpeg's acompressor).
struct Compress { double threshold_db = -20.0, ratio = 2.0, attack_ms = 20.0, release_ms = 250.0; };
/// A small room's reflections (0.35 s), mixed in at this level.
struct Room { double mix = 0.0; };
struct Gain { double factor = 1.0; };
/// No sample above this: the gain is lowered just before a peak and comes back over 50 ms.
struct Limit { double ceiling = 1.0; };
using Step = std::variant<Tape, Pitch, HighPass, LowShelf, HighShelf, Peak, Compress, Room, Gain, Limit>;

/// How much faster the engine must speak for the steps' tapes to leave the length as it was.
double PaceOf(const std::vector<Step>& steps);
/// Runs the steps in order on the samples. Returns what word times are to be multiplied by.
double ApplySteps(const std::vector<Step>& steps, int sample_rate, std::vector<float>* samples);

// --- voices.cc: the inventory and how each voice and effect is made ---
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

// --- hold.cc: changes to the sound after the engine made it ---
/// The sounding part of a word, in samples: first to last moment above a tenth of the word's own
/// peak, the peak taken in the middle half of [start, end] seconds so a neighbour's never counts.
std::pair<std::size_t, std::size_t> SoundingSpan(const std::vector<float>& samples, int sample_rate, double start,
                                                 double end);
struct HeldSound {
    double own_seconds = 0.0;    // the sounding part as the engine made it
    double seconds = 0.0;        // as it is now
    double added_seconds = 0.0;  // how much longer the clip is
    double at_seconds = 0.0;     // where the change starts: everything after shifts by added_seconds
    double factor = 1.0;         // how many times longer the drawn-out middle of the sound is
    bool clamped = false;        // `seconds` would have taken it past kMaxHoldFactor
};
/// Lengthens the word between word_start and word_end (seconds) in place until its sounding part
/// lasts `seconds`, one voice period at a time: each output period is a blend of two neighbouring
/// source periods. Never past `max_factor` (at most kMaxHoldFactor). The same arguments give the same samples.
HeldSound HoldSound(std::vector<float>* samples, int sample_rate, double word_start, double word_end, double seconds,
                    std::uint32_t seed, double max_factor = kMaxHoldFactor);
/// Scales [start, end] seconds by a gain going from `from` to `to`, eased in and out over 60 ms.
void ChangeLevel(std::vector<float>* samples, int sample_rate, double start, double end, double from, double to);

// --- kokoro.cc ---
std::unique_ptr<Synthesizer> MakeKokoro(const SynthesizerOptions& options);

}  // namespace tts::internal

#endif  // TTS_SRC_INTERNAL_H_
