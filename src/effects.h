// What is done to the engine's samples to make a voice or an effect.
#ifndef TTS_SRC_EFFECTS_H_
#define TTS_SRC_EFFECTS_H_

#include <variant>
#include <vector>

namespace tts::internal {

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

}  // namespace tts::internal

#endif  // TTS_SRC_EFFECTS_H_
