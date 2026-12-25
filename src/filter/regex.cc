#include "filter/regex.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace tts::filter_internal {

std::size_t Match::Begin(int group) const { return offsets[2 * static_cast<std::size_t>(group)]; }
std::size_t Match::End(int group) const { return offsets[2 * static_cast<std::size_t>(group) + 1]; }
bool Match::Has(int group) const {
    return 2 * static_cast<std::size_t>(group) + 1 < offsets.size() && Begin(group) != PCRE2_UNSET;
}
std::string Match::Group(int group) const {
    return Has(group) ? subject->substr(Begin(group), End(group) - Begin(group)) : std::string();
}

Regex::Regex(const std::string& pattern) {
    int error = 0;
    PCRE2_SIZE at = 0;
    pcre2_code* compiled = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(),
                                         PCRE2_UTF | PCRE2_UCP, &error, &at, nullptr);
    if (compiled == nullptr) {
        PCRE2_UCHAR message[256];
        pcre2_get_error_message(error, message, sizeof(message));
        throw std::runtime_error("tts: bad pattern at " + std::to_string(at) + ": " +
                                 reinterpret_cast<const char*>(message) + ": " + pattern);
    }
    code_ = compiled;
}
Regex::~Regex() { pcre2_code_free(static_cast<pcre2_code*>(code_)); }

std::optional<Match> Regex::Search(const std::string& subject, std::size_t from, bool anchored) const {
    pcre2_code* code = static_cast<pcre2_code*>(code_);
    pcre2_match_data* data = pcre2_match_data_create_from_pattern(code, nullptr);
    const int found = pcre2_match(code, reinterpret_cast<PCRE2_SPTR>(subject.data()), subject.size(), from,
                                  anchored ? PCRE2_ANCHORED : 0, data, nullptr);
    std::optional<Match> out;
    if (found > 0) {
        const PCRE2_SIZE* ovector = pcre2_get_ovector_pointer(data);
        Match match;
        match.subject = &subject;
        match.offsets.assign(ovector, ovector + 2 * static_cast<std::size_t>(found));
        out = std::move(match);
    }
    pcre2_match_data_free(data);
    return out;
}

std::vector<Match> Regex::FindAll(const std::string& subject) const {
    std::vector<Match> out;
    std::size_t from = 0;
    while (from <= subject.size()) {
        std::optional<Match> match = Search(subject, from);
        if (!match) {
            break;
        }
        from = match->End();
        if (match->End() == match->Begin()) {
            ++from;
            while (from < subject.size() && (static_cast<unsigned char>(subject[from]) & 0xC0) == 0x80) {
                ++from;
            }
        }
        out.push_back(std::move(*match));
    }
    return out;
}

bool Regex::Full(const std::string& subject) const {
    const std::optional<Match> match = Search(subject, 0, true);
    return match && match->End() == subject.size();
}

std::string Escape(const std::string& literal) {
    std::string out;
    for (const char c : literal) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80 && !std::isalnum(u) && c != '_') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string Join(const std::vector<std::string>& parts, const std::string& with) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        out += (i == 0 ? "" : with) + parts[i];
    }
    return out;
}

std::vector<std::string> Split(const std::string& text, char at) {
    std::vector<std::string> out;
    std::size_t from = 0;
    while (true) {
        const std::size_t found = text.find(at, from);
        out.push_back(text.substr(from, found == std::string::npos ? found : found - from));
        if (found == std::string::npos) {
            return out;
        }
        from = found + 1;
    }
}

std::string Upper(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return text;
}

/// The length in code points, as Python counts a string.
std::size_t Length(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

bool IsAsciiAlpha(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    });
}

bool IsAsciiLower(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}

}  // namespace tts::filter_internal
