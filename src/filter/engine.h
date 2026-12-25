// Internals of the English filter engine. Not a public header.
#ifndef TTS_SRC_FILTER_ENGINE_H_
#define TTS_SRC_FILTER_ENGINE_H_

#include "tts/filter.h"
#include "tts/text.h"
#include "filter/regex.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tts::filter_internal {

using Replace = std::function<std::optional<std::string>(const Match&)>;

struct Filter {
    std::string name;
    const Regex* pattern;
    Replace replace;
};

struct Lexicon {
    std::unique_ptr<Regex> pattern;
    std::unordered_map<std::string, std::string> say;
};

std::string FirstPart(const std::string& language);
Lexicon LexiconFor(const std::vector<LexiconEntry>& entries, const std::string& language);
std::vector<Filter> EnglishFilters(const std::string& words_dir);
std::pair<std::string, std::vector<TextSpan>> Substitute(
    const Regex& pattern, const std::string& text, const Replace& replace,
    const std::vector<std::pair<std::size_t, std::size_t>>& protected_ranges);
std::size_t Back(const TextStep& step, std::size_t pos, bool is_end);
std::vector<std::size_t> CodePoints(const std::string& text);
std::string ReadHandle(const std::string& handle, const std::string& words_dir);
std::vector<std::string> FindHandles(const std::string& text);

}  // namespace tts::filter_internal

#endif  // TTS_SRC_FILTER_ENGINE_H_
