// Numbers in words, as num2words writes them.
#ifndef TTS_SRC_NUMBERS_H_
#define TTS_SRC_NUMBERS_H_

#include <string>

namespace tts::internal {

std::string NumberWords(long n);  // 123 -> "one hundred and twenty-three"
std::string Ordinal(long n);      // 21 -> "twenty-first"
std::string Year(long n);         // 1999 -> "nineteen ninety-nine"

}  // namespace tts::internal

#endif  // TTS_SRC_NUMBERS_H_
