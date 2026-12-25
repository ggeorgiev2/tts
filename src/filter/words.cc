#include "filter/words.h"

#include <string>
#include <unordered_map>

namespace tts::filter_internal {

const char* const kOnes[] = {"zero",    "one",     "two",       "three",    "four",     "five",    "six",
                             "seven",   "eight",   "nine",      "ten",      "eleven",   "twelve",  "thirteen",
                             "fourteen", "fifteen", "sixteen",   "seventeen", "eighteen", "nineteen"};
const char* const kTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

/// English words with "and" after hundreds: 105 is "one hundred and five".
std::string Words(std::uint64_t n) {
    if (n >= 10000) {
        for (const auto& [size, name] : {std::pair<std::uint64_t, const char*>{1000000, "million"}, {1000, "thousand"}}) {
            if (n >= size) {
                const std::uint64_t head = n / size;
                const std::uint64_t rest = n % size;
                const std::string tail = rest == 0 ? "" : (rest < 100 ? " and " : " ") + Words(rest);
                return Words(head) + " " + name + tail;
            }
        }
    }
    if (n < 20) {
        return kOnes[n];
    }
    if (n < 100) {
        return std::string(kTens[n / 10]) + (n % 10 != 0 ? std::string("-") + kOnes[n % 10] : "");
    }
    if (n < 1000) {
        const std::string head = std::string(kOnes[n / 100]) + " hundred";
        return head + (n % 100 != 0 ? " and " + Words(n % 100) : "");
    }
    const std::string head = Words(n / 1000) + " thousand";
    const std::uint64_t rest = n % 1000;
    if (rest == 0) {
        return head;
    }
    return head + (rest < 100 ? " and " : " ") + Words(rest);
}

std::string Ordinal(std::uint64_t n) {
    const std::string spoken = Words(n);
    const std::size_t at = spoken.find('-') != std::string::npos ? spoken.rfind('-') : spoken.rfind(' ');
    const std::string head = at == std::string::npos ? "" : spoken.substr(0, at + 1);  // with its separator
    std::string last = at == std::string::npos ? spoken : spoken.substr(at + 1);
    static const std::unordered_map<std::string, std::string> irregular = {
        {"one", "first"}, {"two", "second"}, {"three", "third"},   {"five", "fifth"},
        {"eight", "eighth"}, {"nine", "ninth"}, {"twelve", "twelfth"}};
    const auto found = irregular.find(last);
    if (found != irregular.end()) {
        last = found->second;
    } else if (!last.empty() && last.back() == 'y') {
        last = last.substr(0, last.size() - 1) + "ieth";
    } else {
        last += "th";
    }
    return head + last;
}

/// 1891 is "eighteen ninety-one", 1900 "nineteen hundred", 2005 "two thousand and five".
std::string Year(std::uint64_t n) {
    if (n < 1000 || n >= 10000) {
        return Words(n);
    }
    if (n >= 2000 && n < 2010) {
        return Words(n);
    }
    const std::uint64_t head = n / 100;
    const std::uint64_t tail = n % 100;
    if (tail == 0) {
        return Words(head) + " hundred";
    }
    if (tail < 10) {
        return Words(head) + " oh " + Words(tail);
    }
    return Words(head) + " " + Words(tail);
}

/// 14 is "14th": the date filters write a day as an ordinal in figures, and the number filter
/// spells it.
std::string OrdinalDigits(std::uint64_t n) {
    const char* suffix = "th";
    if (!(n % 100 >= 10 && n % 100 <= 20)) {
        suffix = n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    }
    return std::to_string(n) + suffix;
}

/// The digits of a figure as a number; nothing when it is too long to be one.
std::optional<std::uint64_t> Number(const std::string& figure) {
    std::string digits;
    for (const char c : figure) {
        if (c >= '0' && c <= '9') {
            digits.push_back(c);
        }
    }
    if (digits.empty() || digits.size() > 18) {
        return std::nullopt;
    }
    return std::stoull(digits);
}

std::uint64_t Int(const std::string& digits) {
    return std::stoull(digits);
}

/// 1500000 as "1,500,000".
std::string Grouped(std::uint64_t n) {
    std::string digits = std::to_string(n);
    for (std::size_t at = digits.size(); at > 3; at -= 3) {
        digits.insert(at - 3, ",");
    }
    return digits;
}

}  // namespace tts::filter_internal
