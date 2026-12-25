// A text whose spans are said in different voices, joined into one clip.
#ifndef TTS_SRC_JOINED_SPEECH_H_
#define TTS_SRC_JOINED_SPEECH_H_

#include "tts/tts.h"

#include <functional>
#include <string>
#include <string_view>

namespace tts::internal {

/// Says one voice's text. The last argument, set when that text has <level> marks, is how loud the
/// voice would be without them.
using SayPart = std::function<Speech(std::string_view text, const SpeakOptions& options, double* reading)>;

Speech SpeakJoined(const std::string& text, const SpeakOptions& options, const SayPart& say);

}  // namespace tts::internal

#endif  // TTS_SRC_JOINED_SPEECH_H_
