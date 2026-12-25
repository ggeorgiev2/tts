// Speech with its <hold> and <level> marks: said in one pass, then changed.
#ifndef TTS_SRC_MARKED_SPEECH_H_
#define TTS_SRC_MARKED_SPEECH_H_

#include "speaker.h"
#include "tts/tts.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tts::internal {

/// What a layer above does between the marks and the voice's own steps: `stretch` is how much longer
/// those steps make the clip, `skip_words` the first and last word of each <level skip="k">.
using AfterMarks = std::function<void(const Made& made, double stretch,
                                      const std::vector<std::pair<std::size_t, std::size_t>>& skip_words,
                                      Speech* speech)>;

/// `reading` (optional) is set to how loud the voice would be without the caller's <level> marks,
/// so parts are matched by their voices and a level stays heard; it is left alone when the text has
/// none. `skips` is how many skips the text holds.
Speech SpeakMarked(Speaker& speaker, const std::string& marked, const SpeakOptions& options,
                   double* reading = nullptr, std::size_t skips = 0, const AfterMarks& after = nullptr);

}  // namespace tts::internal

#endif  // TTS_SRC_MARKED_SPEECH_H_
