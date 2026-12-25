// Number, ordinal and year spelling used by the text filters. Not a public header.
#ifndef TTS_SRC_FILTER_WORDS_H_
#define TTS_SRC_FILTER_WORDS_H_

#include <cstdint>
#include <optional>
#include <string>

namespace tts::filter_internal {

std::string Words(std::uint64_t n);
std::string Ordinal(std::uint64_t n);
std::string Year(std::uint64_t n);
std::string OrdinalDigits(std::uint64_t n);
std::optional<std::uint64_t> Number(const std::string& figure);
std::uint64_t Int(const std::string& digits);
std::string Grouped(std::uint64_t n);

}  // namespace tts::filter_internal

#endif  // TTS_SRC_FILTER_WORDS_H_
