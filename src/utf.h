// UTF-8 to code points and back.
#ifndef TTS_SRC_UTF_H_
#define TTS_SRC_UTF_H_

#include <string>
#include <string_view>

namespace tts::internal {

std::u32string ToU32(std::string_view utf8);
std::string ToUtf8(std::u32string_view text);

}  // namespace tts::internal

#endif  // TTS_SRC_UTF_H_
