// Internals of the text filters: PCRE2 wrapper and small string helpers. Not a public header.
#ifndef TTS_SRC_FILTER_REGEX_H_
#define TTS_SRC_FILTER_REGEX_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace tts::filter_internal {

struct Match {
    const std::string* subject = nullptr;
    std::vector<std::size_t> offsets;

    std::size_t Begin(int group = 0) const;
    std::size_t End(int group = 0) const;
    bool Has(int group) const;
    std::string Group(int group = 0) const;
};

class Regex {
   public:
    explicit Regex(const std::string& pattern);
    ~Regex();
    Regex(const Regex&) = delete;
    Regex& operator=(const Regex&) = delete;

    std::optional<Match> Search(const std::string& subject, std::size_t from = 0, bool anchored = false) const;
    std::vector<Match> FindAll(const std::string& subject) const;
    bool Full(const std::string& subject) const;

   private:
    void* code_ = nullptr;  // pcre2_code*
};

std::string Escape(const std::string& literal);
std::string Join(const std::vector<std::string>& parts, const std::string& with);
std::vector<std::string> Split(const std::string& text, char at);
std::string Upper(std::string text);
std::size_t Length(const std::string& text);
bool IsAsciiAlpha(const std::string& text);
bool IsAsciiLower(const std::string& text);

}  // namespace tts::filter_internal

#endif  // TTS_SRC_FILTER_REGEX_H_
