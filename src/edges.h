// The silence before and after the speech.
#ifndef TTS_SRC_EDGES_H_
#define TTS_SRC_EDGES_H_

#include "tts/tts.h"

namespace tts::internal {

/// The engine leaves silence before the first sound (about 0.3 s) and after the last (up to
/// 0.9 s): it goes, keeping 50 ms each side. A sound is over when it has faded below -55 dBFS,
/// so a quiet last sound such as the "s" of "Yes" is kept whole, and the engine's noise floor
/// (about -65 dBFS) is not taken for speech. The model's word times only guard it: they run up
/// to 0.2 s past the last sound, so they do not place the cut, but a first or last word (or
/// skip) that is all quieter than that is kept by its times. Every time moves with the front cut.
void TrimEdges(Speech* speech);

}  // namespace tts::internal

#endif  // TTS_SRC_EDGES_H_
