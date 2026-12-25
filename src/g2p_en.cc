// English text to Kokoro phonemes: a C++ port of misaki 0.9.4's English G2P (misaki/en.py,
// Apache-2.0, by hexgrad), the code the Python `kokoro` package runs before the model.
//
// Ported as written: dictionary lookup (gold, then silver), the -s/-ed/-ing rules, stress rules,
// numbers and money, the special cases (a, an, the, to, in, used ...), the right-to-left pass that
// knows what sound follows, compound stress, and the espeak-ng fallback mapping.
//
// Not ported: spaCy. misaki uses spaCy to split text into tokens and to tag each with a part of
// speech. Here a small rule tokenizer follows spaCy's punctuation rules, and tags come from rules
// (see TagTokens). A word whose pronunciation depends on its part of speech ("record", "live")
// gets the dictionary's default unless a nearby word settles it; "[word](/phonemes/)" overrides.
#include "g2p.h"

#include "espeak.h"
#include "numbers.h"
#include "utf.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tts::internal {
namespace {

using U32 = std::u32string;

// ------------------------------------------------------------ characters

bool IsDigit(char32_t c) { return c >= U'0' && c <= U'9'; }

bool IsUpper(char32_t c) {
    if (c < 0x80) {
        return c >= U'A' && c <= U'Z';
    }
    if (c >= 0xC0 && c <= 0xDE) {
        return c != 0xD7;
    }
    if (c >= 0x100 && c <= 0x17F) {
        if (c == 0x138 || c == 0x149 || c == 0x17F) {
            return false;
        }
        if (c == 0x178) {
            return true;
        }
        const bool odd_upper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
        return odd_upper ? (c % 2 == 1) : (c % 2 == 0);
    }
    return (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F);
}

bool IsLower(char32_t c) {
    if (c < 0x80) {
        return c >= U'a' && c <= U'z';
    }
    if (c == 0xAA || c == 0xB5 || c == 0xBA) {
        return true;
    }
    if (c >= 0xDF && c <= 0xFF) {
        return c != 0xF7;
    }
    if (c >= 0x100 && c <= 0x17F) {
        return !IsUpper(c);
    }
    return (c >= 0x250 && c <= 0x2AF) || (c >= 0x3B1 && c <= 0x3C9) || (c >= 0x430 && c <= 0x44F) || c == 0x1D4A ||
           c == 0x1D7B;
}

bool IsAlpha(char32_t c) { return IsUpper(c) || IsLower(c) || (c >= 0x2B0 && c <= 0x2C1); }

char32_t Lower(char32_t c) {
    if (!IsUpper(c)) {
        return c;
    }
    if (c < 0x80 || (c >= 0xC0 && c <= 0xDE) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F)) {
        return c + 0x20;
    }
    if (c == 0x178) {
        return 0xFF;
    }
    return c + 1;
}

char32_t Upper(char32_t c) {
    if (!IsLower(c) || c == 0xDF || c == 0xAA || c == 0xB5 || c == 0xBA || (c >= 0x250 && c <= 0x2AF) || c > 0x44F) {
        return c;
    }
    if (c < 0x80 || (c >= 0xE0 && c <= 0xFE) || (c >= 0x3B1 && c <= 0x3C9) || (c >= 0x430 && c <= 0x44F)) {
        return c - 0x20;
    }
    if (c == 0xFF) {
        return 0x178;
    }
    return IsUpper(c - 1) ? c - 1 : c;
}

U32 Lower(const U32& s) {
    U32 out = s;
    for (char32_t& c : out) {
        c = Lower(c);
    }
    return out;
}

U32 Upper(const U32& s) {
    U32 out = s;
    for (char32_t& c : out) {
        c = Upper(c);
    }
    return out;
}

U32 Capitalize(const U32& s) {
    U32 out = Lower(s);
    if (!out.empty()) {
        out[0] = Upper(out[0]);
    }
    return out;
}

bool AllAlpha(const U32& s) {  // Python's str.isalpha()
    return !s.empty() && std::all_of(s.begin(), s.end(), IsAlpha);
}

bool AllDigits(const U32& s) { return !s.empty() && std::all_of(s.begin(), s.end(), IsDigit); }

bool In(char32_t c, std::u32string_view set) { return set.find(c) != std::u32string_view::npos; }

bool EndsWith(const U32& s, std::u32string_view tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

U32 Replace(U32 s, std::u32string_view from, std::u32string_view to) {
    for (std::size_t at = s.find(from); at != U32::npos; at = s.find(from, at + to.size())) {
        s.replace(at, from.size(), to);
    }
    return s;
}

U32 Without(const U32& s, char32_t c) {
    U32 out;
    for (char32_t x : s) {
        if (x != c) {
            out.push_back(x);
        }
    }
    return out;
}

constexpr std::u32string_view kApostrophes = U"'‘’";
constexpr std::u32string_view kSubtokenJunks = U"',-._‘’/";
constexpr std::u32string_view kPuncts = U";:,.!?—…\"“”";
constexpr std::u32string_view kNonQuotePuncts = U";:,.!?—…";
constexpr std::u32string_view kConsonants = U"bdfhjklmnpstvwzðŋɡɹɾʃʒʤʧθ";
constexpr std::u32string_view kUsTaus = U"AIOWYiuæɑəɛɪɹʊʌ";
constexpr std::u32string_view kVowels = U"AIOQWYaiuæɑɒɔəɛɜɪʊʌᵻ";
constexpr std::u32string_view kDiphthongs = U"AIOQWYʤʧ";
constexpr char32_t kPrimary = U'ˈ';
constexpr char32_t kSecondary = U'ˌ';

bool HasChar(const U32& s, char32_t c) { return s.find(c) != U32::npos; }

bool InLexiconOrds(const U32& s) {
    return std::all_of(s.begin(), s.end(), [](char32_t c) {
        return c == 39 || c == 45 || (c >= 65 && c <= 90) || (c >= 97 && c <= 122);
    });
}

bool AllJunk(const U32& s) {
    return std::all_of(s.begin(), s.end(), [](char32_t c) { return In(c, kSubtokenJunks); });
}

using Stress = std::optional<double>;

U32 Restress(const U32& ps) {
    // Move each stress mark to just before the next vowel.
    std::vector<std::pair<double, char32_t>> items;
    for (std::size_t i = 0; i < ps.size(); ++i) {
        items.emplace_back(static_cast<double>(i), ps[i]);
    }
    for (std::size_t i = 0; i < ps.size(); ++i) {
        if (ps[i] == kPrimary || ps[i] == kSecondary) {
            for (std::size_t j = i; j < ps.size(); ++j) {
                if (In(ps[j], kVowels)) {
                    items[i].first = static_cast<double>(j) - 0.5;
                    break;
                }
            }
        }
    }
    std::stable_sort(items.begin(), items.end());
    U32 out;
    for (const auto& item : items) {
        out.push_back(item.second);
    }
    return out;
}

U32 ApplyStress(const U32& ps, Stress stress) {
    if (!stress) {
        return ps;
    }
    const double s = *stress;
    const bool primary = HasChar(ps, kPrimary);
    const bool secondary = HasChar(ps, kSecondary);
    const bool vowels = std::any_of(ps.begin(), ps.end(), [](char32_t c) { return In(c, kVowels); });
    if (s < -1) {
        return Without(Without(ps, kPrimary), kSecondary);
    }
    if (s == -1 || ((s == 0 || s == -0.5) && primary)) {
        U32 out = Without(ps, kSecondary);
        std::replace(out.begin(), out.end(), kPrimary, kSecondary);
        return out;
    }
    if ((s == 0 || s == 0.5 || s == 1) && !primary && !secondary) {
        return vowels ? Restress(U32(1, kSecondary) + ps) : ps;
    }
    if (s >= 1 && !primary && secondary) {
        U32 out = ps;
        std::replace(out.begin(), out.end(), kSecondary, kPrimary);
        return out;
    }
    if (s > 1 && !primary && !secondary) {
        return vowels ? Restress(U32(1, kPrimary) + ps) : ps;
    }
    return ps;
}

int StressWeight(const U32& ps) {
    int weight = 0;
    for (char32_t c : ps) {
        weight += In(c, kDiphthongs) ? 2 : 1;
    }
    return weight;
}

// ------------------------------------------------------------ tokens

struct Token {
    U32 text;
    std::string tag;
    bool space = false;  // whitespace follows
    std::optional<U32> phonemes;
    bool is_head = true;
    std::optional<U32> alias;
    Stress stress;
    U32 currency;
    std::string num_flags;
    bool prespace = false;
    std::optional<int> rating;
};

struct Context {
    std::optional<bool> future_vowel;
    bool future_to = false;
};

using Found = std::optional<std::pair<U32, int>>;  // phonemes and rating

Token MergeTokens(const std::vector<Token>& tokens, std::size_t from, std::size_t to, bool with_phonemes) {
    Token out;
    std::unordered_set<double> stresses;
    bool all_rated = true;
    int rating = 9;
    std::size_t best = from;
    int best_weight = -1;
    U32 phonemes;
    for (std::size_t i = from; i < to; ++i) {
        const Token& t = tokens[i];
        out.text += t.text;
        if (i + 1 < to && t.space) {
            out.text += U' ';
        }
        if (t.stress) {
            stresses.insert(*t.stress);
        }
        if (!t.currency.empty() && t.currency > out.currency) {
            out.currency = t.currency;
        }
        for (char c : t.num_flags) {
            if (out.num_flags.find(c) == std::string::npos) {
                out.num_flags.push_back(c);
            }
        }
        if (t.rating) {
            rating = std::min(rating, *t.rating);
        } else {
            all_rated = false;
        }
        int weight = 0;
        for (char32_t c : t.text) {
            weight += c == Lower(c) ? 1 : 2;
        }
        if (weight > best_weight) {
            best_weight = weight;
            best = i;
        }
        if (with_phonemes) {
            const bool has = t.phonemes && !t.phonemes->empty();
            if (t.prespace && !phonemes.empty() && phonemes.back() != U' ' && has) {
                phonemes.push_back(U' ');
            }
            if (t.phonemes) {
                phonemes += *t.phonemes;
            }
        }
    }
    std::sort(out.num_flags.begin(), out.num_flags.end());
    out.tag = tokens[best].tag;
    out.space = tokens[to - 1].space;
    out.is_head = tokens[from].is_head;
    out.prespace = tokens[from].prespace;
    if (stresses.size() == 1) {
        out.stress = *stresses.begin();
    }
    if (all_rated) {
        out.rating = rating;
    }
    if (with_phonemes) {
        out.phonemes = phonemes;
    }
    return out;
}

// misaki's SUBTOKEN_REGEX, by hand. Characters no alternative matches are dropped, as findall does.
std::vector<U32> Subtokenize(const U32& word) {
    std::vector<U32> out;
    const std::size_t n = word.size();
    auto apostrophe = [&](std::size_t i) { return i < n && In(word[i], kApostrophes); };
    auto letter = [&](std::size_t i) { return i < n && IsAlpha(word[i]); };
    std::size_t i = 0;
    while (i < n) {
        std::size_t end = i;
        // ^['‘’]+
        if (i == 0 && apostrophe(i)) {
            while (apostrophe(end)) {
                ++end;
            }
        }
        // \p{Lu}(?=\p{Lu}\p{Ll})
        if (end == i && IsUpper(word[i]) && i + 2 < n && IsUpper(word[i + 1]) && IsLower(word[i + 2])) {
            end = i + 1;
        }
        // (?:^-)?(?:\d?[,.]?\d)+
        if (end == i) {
            std::size_t p = i;
            if (i == 0 && word[i] == U'-') {
                ++p;
            }
            const std::size_t first = p;
            while (true) {
                auto digit = [&](std::size_t k) { return k < n && IsDigit(word[k]); };
                auto sep = [&](std::size_t k) { return k < n && (word[k] == U',' || word[k] == U'.'); };
                if (digit(p) && sep(p + 1) && digit(p + 2)) {
                    p += 3;
                } else if (digit(p) && digit(p + 1)) {
                    p += 2;
                } else if (sep(p) && digit(p + 1)) {
                    p += 2;
                } else if (digit(p)) {
                    p += 1;
                } else {
                    break;
                }
            }
            if (p > first) {
                end = p;
            }
        }
        // [-_]+
        if (end == i && (word[i] == U'-' || word[i] == U'_')) {
            while (end < n && (word[end] == U'-' || word[end] == U'_')) {
                ++end;
            }
        }
        // ['‘’]{2,}
        if (end == i && apostrophe(i) && apostrophe(i + 1)) {
            while (apostrophe(end)) {
                ++end;
            }
        }
        // \p{L}*?(?:['‘’]\p{L})*?\p{Ll}(?=\p{Lu})
        if (end == i) {
            for (std::size_t a = i; end == i; ++a) {
                for (std::size_t b = a;; b += 2) {
                    if (b < n && IsLower(word[b]) && b + 1 < n && IsUpper(word[b + 1])) {
                        end = b + 1;
                        break;
                    }
                    if (!(apostrophe(b) && letter(b + 1))) {
                        break;
                    }
                }
                if (!letter(a)) {
                    break;
                }
            }
        }
        // \p{L}+(?:['‘’]\p{L})*
        if (end == i && letter(i)) {
            while (letter(end)) {
                ++end;
            }
            while (apostrophe(end) && letter(end + 1)) {
                end += 2;
            }
        }
        // [^-_\p{L}'‘’\d]
        if (end == i && !letter(i) && !apostrophe(i) && !IsDigit(word[i]) && word[i] != U'-' && word[i] != U'_') {
            end = i + 1;
        }
        // ['‘’]+$
        if (end == i && apostrophe(i)) {
            std::size_t p = i;
            while (apostrophe(p)) {
                ++p;
            }
            if (p == n) {
                end = p;
            }
        }
        if (end == i) {
            ++i;
            continue;
        }
        out.push_back(word.substr(i, end - i));
        i = end;
    }
    return out;
}

// ------------------------------------------------------------ the dictionaries

struct Entry {
    bool by_tag = false;
    U32 plain;
    // For by_tag: tag -> phonemes, where no phonemes means "spell it out".
    std::vector<std::pair<std::string, std::optional<U32>>> tags;

    const std::optional<U32>* Find(const std::string& tag) const {
        for (const auto& item : tags) {
            if (item.first == tag) {
                return &item.second;
            }
        }
        return nullptr;
    }
};

using Dictionary = std::unordered_map<U32, std::shared_ptr<const Entry>>;

Dictionary LoadDictionary(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("pronunciation dictionary not found: " + path);
    }
    const nlohmann::json json = nlohmann::json::parse(in);
    Dictionary d;
    d.reserve(json.size() * 2);
    for (const auto& [key, value] : json.items()) {
        auto entry = std::make_shared<Entry>();
        if (value.is_string()) {
            entry->plain = ToU32(value.get<std::string>());
        } else {
            entry->by_tag = true;
            for (const auto& [tag, ps] : value.items()) {
                entry->tags.emplace_back(tag, ps.is_null() ? std::nullopt
                                                           : std::optional<U32>(ToU32(ps.get<std::string>())));
            }
        }
        d[ToU32(key)] = std::move(entry);
    }
    // misaki's grow_dictionary: a lowercase word is also known capitalized, and the reverse.
    std::vector<std::pair<U32, std::shared_ptr<const Entry>>> grown;
    for (const auto& [key, entry] : d) {
        if (key.size() < 2) {
            continue;
        }
        const U32 lower = Lower(key);
        if (key == lower) {
            const U32 capitalized = Capitalize(key);
            if (key != capitalized) {
                grown.emplace_back(capitalized, entry);
            }
        } else if (key == Capitalize(lower)) {
            grown.emplace_back(lower, entry);
        }
    }
    for (auto& item : grown) {
        d.try_emplace(std::move(item.first), std::move(item.second));
    }
    return d;
}

std::string ParentTag(const std::string& tag) {
    if (tag.rfind("VB", 0) == 0) {
        return "VERB";
    }
    if (tag.rfind("NN", 0) == 0) {
        return "NOUN";
    }
    if (tag.rfind("ADV", 0) == 0 || tag.rfind("RB", 0) == 0) {
        return "ADV";
    }
    if (tag.rfind("ADJ", 0) == 0 || tag.rfind("JJ", 0) == 0) {
        return "ADJ";
    }
    return tag;
}

const char* CurrencyUnit(const U32& symbol, int part) {
    if (symbol == U"$") {
        return part == 0 ? "dollar" : "cent";
    }
    if (symbol == U"£") {
        return part == 0 ? "pound" : "pence";
    }
    if (symbol == U"€") {
        return part == 0 ? "euro" : "cent";
    }
    return nullptr;
}

class Lexicon {
   public:
    Lexicon(const std::string& dir, bool british) : british_(british) {
        const std::string prefix = (std::filesystem::path(dir) / (british ? "gb" : "us")).string();
        golds_ = LoadDictionary(prefix + "_gold.json");
        silvers_ = LoadDictionary(prefix + "_silver.json");
    }

    Found Call(const Token& tk, const Context* ctx) const {
        U32 word = tk.alias ? *tk.alias : tk.text;
        for (char32_t& c : word) {
            if (c == 0x2018 || c == 0x2019) {
                c = U'\'';
            }
        }
        Stress stress;
        if (word != Lower(word)) {
            stress = word == Upper(word) ? 2.0 : 0.5;
        }
        if (Found found = GetWord(word, tk.tag, stress, ctx)) {
            return Found({ApplyStress(AppendCurrency(found->first, tk.currency), tk.stress), found->second});
        }
        if (IsNumber(word, tk.is_head)) {
            if (Found found = GetNumber(word, tk.currency, tk.is_head, tk.num_flags)) {
                return Found({ApplyStress(found->first, tk.stress), found->second});
            }
        }
        return std::nullopt;
    }

    bool InGold(const U32& word) const { return golds_.count(word) != 0; }

   private:
    const Entry* Gold(const U32& word) const {
        const auto it = golds_.find(word);
        return it == golds_.end() ? nullptr : it->second.get();
    }
    const Entry* Silver(const U32& word) const {
        const auto it = silvers_.find(word);
        return it == silvers_.end() ? nullptr : it->second.get();
    }
    U32 GoldPlain(const char32_t* word) const {
        const Entry* entry = Gold(word);
        if (entry == nullptr) {
            throw std::runtime_error("the dictionary lacks the word " + ToUtf8(word));
        }
        if (!entry->by_tag) {
            return entry->plain;
        }
        const auto* ps = entry->Find("DEFAULT");
        return ps != nullptr && *ps ? **ps : U32();
    }

    Found GetNnp(const U32& word) const {
        U32 ps;
        for (char32_t c : word) {
            if (!IsAlpha(c)) {
                continue;
            }
            const Entry* entry = Gold(U32(1, Upper(c)));
            if (entry == nullptr || entry->by_tag) {
                return std::nullopt;
            }
            ps += entry->plain;
        }
        ps = ApplyStress(ps, 0.0);
        const std::size_t last = ps.rfind(kSecondary);
        if (last != U32::npos) {
            ps[last] = kPrimary;
        }
        return Found({ps, 3});
    }

    static bool IsSymbol(const U32& word) { return word == U"%" || word == U"&" || word == U"+" || word == U"@"; }

    Found GetSpecialCase(const U32& word, const std::string& tag, Stress stress, const Context* ctx) const {
        const std::optional<bool> future_vowel = ctx != nullptr ? ctx->future_vowel : std::nullopt;
        if (IsSymbol(word)) {
            const char32_t* name = word == U"%" ? U"percent" : word == U"&" ? U"and" : word == U"+" ? U"plus" : U"at";
            return Lookup(name, "", std::nullopt, ctx);
        }
        {
            // Letters with dots between them: "U.S.", "a.m."
            std::size_t a = 0;
            std::size_t b = word.size();
            while (a < b && word[a] == U'.') {
                ++a;
            }
            while (b > a && word[b - 1] == U'.') {
                --b;
            }
            if (word.find(U'.', a) < b && AllAlpha(Without(word, U'.'))) {
                std::size_t longest = 0;
                std::size_t run = 0;
                for (char32_t c : word) {
                    run = c == U'.' ? 0 : run + 1;
                    longest = std::max(longest, run);
                }
                if (longest < 3) {
                    return GetNnp(word);
                }
            }
        }
        const bool noun = tag.rfind("NN", 0) == 0;
        if (word == U"a" || word == U"A") {
            return Found({tag == "DT" ? U"ɐ" : U"ˈA", 4});
        }
        if (word == U"am" || word == U"Am" || word == U"AM") {
            if (noun) {
                return GetNnp(word);
            }
            if (!future_vowel || word != U"am" || (stress && *stress > 0)) {
                return Found({GoldPlain(U"am"), 4});
            }
            return Found({U"ɐm", 4});
        }
        if (word == U"an" || word == U"An" || word == U"AN") {
            if (word == U"AN" && noun) {
                return GetNnp(word);
            }
            return Found({U"ɐn", 4});
        }
        if (word == U"I" && tag == "PRP") {
            return Found({U"ˌI", 4});
        }
        if ((word == U"by" || word == U"By" || word == U"BY") && ParentTag(tag) == "ADV") {
            return Found({U"bˈI", 4});
        }
        if (word == U"to" || word == U"To" || (word == U"TO" && (tag == "TO" || tag == "IN"))) {
            if (!future_vowel) {
                return Found({GoldPlain(U"to"), 4});
            }
            return Found({*future_vowel ? U"tʊ" : U"tə", 4});
        }
        if (word == U"in" || word == U"In" || (word == U"IN" && tag != "NNP")) {
            return Found({(!future_vowel || tag != "IN") ? U"ˈɪn" : U"ɪn", 4});
        }
        if (word == U"the" || word == U"The" || (word == U"THE" && tag == "DT")) {
            return Found({(future_vowel && *future_vowel) ? U"ði" : U"ðə", 4});
        }
        if (tag == "IN" && (Lower(word) == U"vs" || Lower(word) == U"vs.")) {
            return Lookup(U"versus", "", std::nullopt, ctx);
        }
        if (word == U"used" || word == U"Used" || word == U"USED") {
            const Entry* entry = Gold(U"used");
            if (entry != nullptr && entry->by_tag) {
                const bool vbd = (tag == "VBD" || tag == "JJ") && ctx != nullptr && ctx->future_to;
                const auto* ps = entry->Find(vbd ? "VBD" : "DEFAULT");
                if (ps != nullptr && *ps) {
                    return Found({**ps, 4});
                }
            }
        }
        return std::nullopt;
    }

    bool IsKnown(const U32& word) const {
        if (Gold(word) != nullptr || IsSymbol(word) || Silver(word) != nullptr) {
            return true;
        }
        if (!AllAlpha(word) || !InLexiconOrds(word)) {
            return false;
        }
        if (word.size() == 1) {
            return true;
        }
        if (word == Upper(word) && Gold(Lower(word)) != nullptr) {
            return true;
        }
        const U32 rest = word.substr(1);
        return rest == Upper(rest);
    }

    Found Lookup(U32 word, std::string tag, Stress stress, const Context* ctx) const {
        std::optional<bool> is_nnp;
        if (word == Upper(word) && Gold(word) == nullptr) {
            word = Lower(word);
            is_nnp = tag == "NNP";
        }
        const Entry* entry = Gold(word);
        int rating = 4;
        if (entry == nullptr && !(is_nnp && *is_nnp)) {
            entry = Silver(word);
            rating = 3;
        }
        std::optional<U32> ps;
        if (entry != nullptr) {
            if (!entry->by_tag) {
                ps = entry->plain;
            } else {
                const std::optional<U32>* chosen = nullptr;
                if (ctx != nullptr && !ctx->future_vowel && entry->Find("None") != nullptr) {
                    chosen = entry->Find("None");
                } else {
                    chosen = entry->Find(tag);
                    if (chosen == nullptr) {
                        chosen = entry->Find(ParentTag(tag));
                    }
                    if (chosen == nullptr) {
                        chosen = entry->Find("DEFAULT");
                    }
                }
                if (chosen != nullptr) {
                    ps = *chosen;
                }
            }
        }
        if (!ps || (is_nnp && *is_nnp && !HasChar(*ps, kPrimary))) {
            if (Found spelled = GetNnp(word)) {
                return spelled;
            }
        }
        if (!ps) {
            return std::nullopt;
        }
        return Found({ApplyStress(*ps, stress), rating});
    }

    std::optional<U32> S(const U32& stem) const {
        if (stem.empty()) {
            return std::nullopt;
        }
        if (In(stem.back(), U"ptkfθ")) {
            return stem + U"s";
        }
        if (In(stem.back(), U"szʃʒʧʤ")) {
            return stem + (british_ ? U"ɪ" : U"ᵻ") + U"z";
        }
        return stem + U"z";
    }

    Found StemS(const U32& word, const std::string& tag, Stress stress, const Context* ctx) const {
        if (word.size() < 3 || word.back() != U's') {
            return std::nullopt;
        }
        U32 stem;
        if (!EndsWith(word, U"ss") && IsKnown(word.substr(0, word.size() - 1))) {
            stem = word.substr(0, word.size() - 1);
        } else if ((EndsWith(word, U"'s") || (word.size() > 4 && EndsWith(word, U"es") && !EndsWith(word, U"ies"))) &&
                   IsKnown(word.substr(0, word.size() - 2))) {
            stem = word.substr(0, word.size() - 2);
        } else if (word.size() > 4 && EndsWith(word, U"ies") && IsKnown(word.substr(0, word.size() - 3) + U"y")) {
            stem = word.substr(0, word.size() - 3) + U"y";
        } else {
            return std::nullopt;
        }
        const Found found = Lookup(stem, tag, stress, ctx);
        if (!found) {
            return std::nullopt;
        }
        const std::optional<U32> ps = S(found->first);
        return ps ? Found({*ps, found->second}) : std::nullopt;
    }

    std::optional<U32> Ed(const U32& stem) const {
        if (stem.empty()) {
            return std::nullopt;
        }
        if (In(stem.back(), U"pkfθʃsʧ")) {
            return stem + U"t";
        }
        if (stem.back() == U'd') {
            return stem + (british_ ? U"ɪ" : U"ᵻ") + U"d";
        }
        if (stem.back() != U't') {
            return stem + U"d";
        }
        if (british_ || stem.size() < 2) {
            return stem + U"ɪd";
        }
        if (In(stem[stem.size() - 2], kUsTaus)) {
            return stem.substr(0, stem.size() - 1) + U"ɾᵻd";
        }
        return stem + U"ᵻd";
    }

    Found StemEd(const U32& word, const std::string& tag, Stress stress, const Context* ctx) const {
        if (word.size() < 4 || word.back() != U'd') {
            return std::nullopt;
        }
        U32 stem;
        if (!EndsWith(word, U"dd") && IsKnown(word.substr(0, word.size() - 1))) {
            stem = word.substr(0, word.size() - 1);
        } else if (word.size() > 4 && EndsWith(word, U"ed") && !EndsWith(word, U"eed") &&
                   IsKnown(word.substr(0, word.size() - 2))) {
            stem = word.substr(0, word.size() - 2);
        } else {
            return std::nullopt;
        }
        const Found found = Lookup(stem, tag, stress, ctx);
        if (!found) {
            return std::nullopt;
        }
        const std::optional<U32> ps = Ed(found->first);
        return ps ? Found({*ps, found->second}) : std::nullopt;
    }

    std::optional<U32> Ing(const U32& stem) const {
        if (stem.empty()) {
            return std::nullopt;
        }
        if (british_) {
            if (stem.back() == U'ə' || stem.back() == U'ː') {
                return std::nullopt;
            }
        } else if (stem.size() > 1 && stem.back() == U't' && In(stem[stem.size() - 2], kUsTaus)) {
            return stem.substr(0, stem.size() - 1) + U"ɾɪŋ";
        }
        return stem + U"ɪŋ";
    }

    Found StemIng(const U32& word, const std::string& tag, Stress stress, const Context* ctx) const {
        if (word.size() < 5 || !EndsWith(word, U"ing")) {
            return std::nullopt;
        }
        const std::size_t n = word.size();
        U32 stem;
        const bool doubled =
            n > 5 && ((In(word[n - 4], U"bcdgklmnprstvxz") && word[n - 5] == word[n - 4]) || EndsWith(word, U"cking"));
        if (n > 5 && IsKnown(word.substr(0, n - 3))) {
            stem = word.substr(0, n - 3);
        } else if (IsKnown(word.substr(0, n - 3) + U"e")) {
            stem = word.substr(0, n - 3) + U"e";
        } else if (doubled && IsKnown(word.substr(0, n - 4))) {
            stem = word.substr(0, n - 4);
        } else {
            return std::nullopt;
        }
        const Found found = Lookup(stem, tag, stress, ctx);
        if (!found) {
            return std::nullopt;
        }
        const std::optional<U32> ps = Ing(found->first);
        return ps ? Found({*ps, found->second}) : std::nullopt;
    }

    Found GetWord(U32 word, const std::string& tag, Stress stress, const Context* ctx) const {
        if (Found special = GetSpecialCase(word, tag, stress, ctx)) {
            return special;
        }
        const U32 wl = Lower(word);
        if (word.size() > 1 && AllAlpha(Without(word, U'\'')) && word != wl && (tag != "NNP" || word.size() > 7) &&
            Gold(word) == nullptr && Silver(word) == nullptr &&
            (word == Upper(word) || word.substr(1) == Lower(word.substr(1))) &&
            (Gold(wl) != nullptr || Silver(wl) != nullptr || StemS(wl, tag, stress, ctx) ||
             StemEd(wl, tag, stress, ctx) || StemIng(wl, tag, stress, ctx))) {
            word = wl;
        }
        if (IsKnown(word)) {
            return Lookup(word, tag, stress, ctx);
        }
        if (EndsWith(word, U"s'") && IsKnown(word.substr(0, word.size() - 2) + U"'s")) {
            return Lookup(word.substr(0, word.size() - 2) + U"'s", tag, stress, ctx);
        }
        if (EndsWith(word, U"'") && IsKnown(word.substr(0, word.size() - 1))) {
            return Lookup(word.substr(0, word.size() - 1), tag, stress, ctx);
        }
        if (Found found = StemS(word, tag, stress, ctx)) {
            return found;
        }
        if (Found found = StemEd(word, tag, stress, ctx)) {
            return found;
        }
        return StemIng(word, tag, stress ? stress : Stress(0.5), ctx);
    }

    U32 AppendCurrency(const U32& ps, const U32& currency) const {
        const char* unit = currency.empty() ? nullptr : CurrencyUnit(currency, 0);
        if (unit == nullptr) {
            return ps;
        }
        const Found plural = StemS(ToU32(std::string(unit) + "s"), "", std::nullopt, nullptr);
        return plural ? ps + U" " + plural->first : ps;
    }

    static bool IsNumber(U32 word, bool is_head) {
        if (std::none_of(word.begin(), word.end(), IsDigit)) {
            return false;
        }
        for (std::u32string_view suffix : {U"ing", U"'d", U"ed", U"'s", U"st", U"nd", U"rd", U"th", U"s"}) {
            if (EndsWith(word, suffix)) {
                word.resize(word.size() - suffix.size());
                break;
            }
        }
        for (std::size_t i = 0; i < word.size(); ++i) {
            const char32_t c = word[i];
            if (!(IsDigit(c) || c == U',' || c == U'.' || (is_head && i == 0 && c == U'-'))) {
                return false;
            }
        }
        return true;
    }

    static long ToLong(const U32& digits) {
        long value = 0;
        for (char32_t c : digits) {
            if (IsDigit(c)) {
                value = value * 10 + static_cast<long>(c - U'0');
                if (value > 999999999999L) {
                    break;
                }
            }
        }
        return value;
    }

    Found GetNumber(U32 word, const U32& currency, bool is_head, const std::string& num_flags) const {
        U32 suffix;
        {
            std::size_t cut = word.size();
            while (cut > 0 && ((word[cut - 1] >= U'a' && word[cut - 1] <= U'z') || word[cut - 1] == U'\'')) {
                --cut;
            }
            suffix = word.substr(cut);
            word.resize(cut);
        }
        const bool ordinal = suffix == U"st" || suffix == U"nd" || suffix == U"rd" || suffix == U"th";
        std::vector<std::pair<U32, int>> result;
        auto add = [&](const Found& found) { result.push_back(found ? *found : std::pair<U32, int>(U32(), 3)); };
        if (!word.empty() && word[0] == U'-') {
            add(Lookup(U"minus", "", std::nullopt, nullptr));
            word.erase(0, 1);
        }
        const bool has_and = num_flags.find('&') != std::string::npos;
        const bool flag_a = num_flags.find('a') != std::string::npos;
        const bool flag_n = num_flags.find('n') != std::string::npos;
        // Reads words such as "one hundred and five"; `first` allows "a" for a leading "one".
        auto extend = [&](const std::string& words, bool first) {
            std::vector<std::string> splits;
            std::string current;
            for (char c : words) {
                if (c >= 'a' && c <= 'z') {
                    current.push_back(c);
                } else if (!current.empty()) {
                    splits.push_back(current);
                    current.clear();
                }
            }
            if (!current.empty()) {
                splits.push_back(current);
            }
            for (std::size_t i = 0; i < splits.size(); ++i) {
                const std::string& w = splits[i];
                if (w != "and" || has_and) {
                    if (first && i == 0 && splits.size() > 1 && w == "one" && flag_a) {
                        result.emplace_back(U"ə", 4);
                    } else {
                        add(Lookup(ToU32(w), "", w == "point" ? Stress(-2.0) : std::nullopt, nullptr));
                    }
                } else if (flag_n && !result.empty()) {
                    result.back().first += U"ən";
                }
            }
        };
        auto extend_num = [&](const U32& digits, bool first) { extend(NumberWords(ToLong(digits)), first); };
        const bool has_dot = HasChar(word, U'.');
        const bool is_currency = [&] {
            if (currency.empty() || CurrencyUnit(currency, 0) == nullptr) {
                return false;
            }
            const std::size_t dot = word.find(U'.');
            if (dot == U32::npos) {
                return true;
            }
            if (word.find(U'.', dot + 1) != U32::npos) {
                return false;
            }
            return word.size() - dot - 1 < 3;
        }();
        if (AllDigits(word) && ordinal) {
            extend(Ordinal(ToLong(word)), true);
        } else if (result.empty() && word.size() == 4 && !(!currency.empty() && CurrencyUnit(currency, 0) != nullptr) &&
                   AllDigits(word)) {
            extend(Year(ToLong(word)), true);
        } else if (!is_head && !has_dot) {
            const U32 num = Without(word, U',');
            if (num.empty()) {
                return std::nullopt;
            }
            if (num[0] == U'0' || num.size() > 3) {
                for (char32_t c : num) {
                    extend_num(U32(1, c), false);
                }
            } else if (num.size() == 3 && !EndsWith(num, U"00")) {
                extend_num(num.substr(0, 1), true);
                if (num[1] == U'0') {
                    add(Lookup(U"O", "", Stress(-2.0), nullptr));
                    extend_num(num.substr(2), false);
                } else {
                    extend_num(num.substr(1), false);
                }
            } else {
                extend_num(num, true);
            }
        } else if (std::count(word.begin(), word.end(), U'.') > 1 || !is_head) {
            bool first = true;
            const U32 plain = Without(word, U',');
            std::size_t at = 0;
            while (at <= plain.size()) {
                std::size_t end = plain.find(U'.', at);
                if (end == U32::npos) {
                    end = plain.size();
                }
                const U32 num = plain.substr(at, end - at);
                at = end + 1;
                if (!num.empty()) {
                    const bool later_nonzero =
                        std::any_of(num.begin() + 1, num.end(), [](char32_t c) { return c != U'0'; });
                    if (num[0] == U'0' || (num.size() != 2 && later_nonzero)) {
                        for (char32_t c : num) {
                            extend_num(U32(1, c), false);
                        }
                    } else {
                        extend_num(num, first);
                    }
                }
                first = false;
            }
        } else if (is_currency) {
            const U32 plain = Without(word, U',');
            const std::size_t dot = plain.find(U'.');
            std::vector<std::pair<long, int>> pairs;  // amount, which unit
            pairs.emplace_back(ToLong(plain.substr(0, dot)), 0);
            if (dot != U32::npos) {
                pairs.emplace_back(ToLong(plain.substr(dot + 1)), 1);
                if (pairs[1].first == 0) {
                    pairs.pop_back();
                } else if (pairs[0].first == 0) {
                    pairs.erase(pairs.begin());
                }
            }
            for (std::size_t i = 0; i < pairs.size(); ++i) {
                if (i > 0) {
                    add(Lookup(U"and", "", std::nullopt, nullptr));
                }
                extend(NumberWords(pairs[i].first), i == 0);
                const std::string unit = CurrencyUnit(currency, pairs[i].second);
                if (pairs[i].first != 1 && unit != "pence") {
                    add(StemS(ToU32(unit + "s"), "", std::nullopt, nullptr));
                } else {
                    add(Lookup(ToU32(unit), "", std::nullopt, nullptr));
                }
            }
        } else {
            std::string words;
            if (AllDigits(word)) {
                words = NumberWords(ToLong(word));
            } else if (!has_dot) {
                const long value = ToLong(Without(word, U','));
                words = ordinal ? Ordinal(value) : NumberWords(value);
            } else {
                const U32 plain = Without(word, U',');
                const std::size_t dot = plain.find(U'.');
                U32 fraction = plain.substr(dot + 1);
                if (dot == 0) {
                    words = "point";
                } else {
                    // As Python reads a float: no trailing zeros, and a whole number has no "point".
                    while (!fraction.empty() && fraction.back() == U'0') {
                        fraction.pop_back();
                    }
                    words = NumberWords(ToLong(plain.substr(0, dot)));
                    if (!fraction.empty()) {
                        words += " point";
                    }
                }
                for (char32_t c : fraction) {
                    words += " " + NumberWords(static_cast<long>(c - U'0'));
                }
            }
            extend(words, true);
        }
        if (result.empty()) {
            return std::nullopt;
        }
        U32 ps;
        int rating = 9;
        for (std::size_t i = 0; i < result.size(); ++i) {
            if (i > 0) {
                ps.push_back(U' ');
            }
            ps += result[i].first;
            rating = std::min(rating, result[i].second);
        }
        std::optional<U32> out = ps;
        if (suffix == U"s" || suffix == U"'s") {
            out = S(ps);
        } else if (suffix == U"ed" || suffix == U"'d") {
            out = Ed(ps);
        } else if (suffix == U"ing") {
            out = Ing(ps);
        }
        return out ? Found({*out, rating}) : std::nullopt;
    }

    bool british_;
    Dictionary golds_;
    Dictionary silvers_;
};

// ------------------------------------------------------------ splitting text into tokens

struct Feature {
    enum Kind { kNone, kStress, kPhonemes, kFlags } kind = kNone;
    double stress = 0;
    U32 text;
};

struct Span {
    std::size_t begin;
    std::size_t end;
    Feature feature;
};

// misaki's preprocess: "[text](feature)" leaves the text and remembers the feature for it.
U32 Preprocess(const U32& input, std::vector<Span>* spans) {
    std::size_t start = 0;
    while (start < input.size() && (input[start] == U' ' || input[start] == U'\t' || input[start] == U'\r')) {
        ++start;
    }
    const U32 text = input.substr(start);
    U32 result;
    std::size_t last = 0;
    std::size_t at = 0;
    while (true) {
        const std::size_t open = text.find(U'[', at);
        if (open == U32::npos) {
            break;
        }
        const std::size_t close = text.find(U']', open + 1);
        if (close == U32::npos) {
            break;
        }
        // [^\]]+ may hold "[" too: the match starts at the first "[" whose "]" is followed by "(".
        if (close == open + 1 || close + 1 >= text.size() || text[close + 1] != U'(') {
            at = open + 1;
            continue;
        }
        const std::size_t paren = text.find(U')', close + 2);
        if (paren == U32::npos) {
            at = open + 1;
            continue;
        }
        const U32 inner = text.substr(open + 1, close - open - 1);
        U32 f = text.substr(close + 2, paren - close - 2);
        Feature feature;
        const std::size_t sign = (!f.empty() && (f[0] == U'-' || f[0] == U'+')) ? 1 : 0;
        if (AllDigits(f.substr(sign))) {
            feature.kind = Feature::kStress;
            feature.stress = static_cast<double>(f[0] == U'-' ? -1 : 1) * std::stod(ToUtf8(f.substr(sign)));
        } else if (f == U"0.5" || f == U"+0.5") {
            feature.kind = Feature::kStress;
            feature.stress = 0.5;
        } else if (f == U"-0.5") {
            feature.kind = Feature::kStress;
            feature.stress = -0.5;
        } else if (f.size() > 1 && f[0] == U'/' && f.back() == U'/') {
            feature.kind = Feature::kPhonemes;
            std::size_t a = 0;
            std::size_t b = f.size();
            while (a < b && f[a] == U'/') {
                ++a;
            }
            while (b > a && f[b - 1] == U'/') {
                --b;
            }
            feature.text = f.substr(a, b - a);
        } else if (f.size() > 1 && f[0] == U'#' && f.back() == U'#') {
            feature.kind = Feature::kFlags;
            feature.text = Without(f, U'#');
        }
        result += text.substr(last, open - last);
        const std::size_t begin = result.size();
        result += inner;
        if (feature.kind != Feature::kNone) {
            spans->push_back(Span{begin, result.size(), feature});
        }
        last = paren + 1;
        at = last;
    }
    result += text.substr(last);
    return result;
}

struct Piece {
    std::size_t begin;
    std::size_t end;
    std::string tag;
};

constexpr std::u32string_view kOpenQuotes = U"\"'`“‘«";
constexpr std::u32string_view kCloseQuotes = U"\"'”’»";
constexpr std::u32string_view kOpenBrackets = U"([{";
constexpr std::u32string_view kCloseBrackets = U")]}";
constexpr std::u32string_view kCurrencySymbols = U"$£€¥";

std::string PunctTag(char32_t c) {
    if (c == U'.' || c == U'!' || c == U'?') {
        return ".";
    }
    if (c == U',') {
        return ",";
    }
    if (c == U':' || c == U';' || c == 0x2014 || c == 0x2013 || c == U'-') {
        return ":";
    }
    if (c == 0x2026 || c == U'*' || c == U'#' || c == U'_') {
        return "NFP";
    }
    return "";
}

bool IsSpecialCase(const U32& s) {
    static const std::unordered_set<U32>* const kCases = new std::unordered_set<U32>{
        U"a.m.",  U"p.m.",  U"e.g.",  U"i.e.",  U"mr.",  U"mrs.",  U"ms.",   U"dr.",   U"prof.", U"st.",
        U"jr.",   U"sr.",   U"inc.",  U"ltd.",  U"co.",  U"corp.", U"bros.", U"vs.",   U"v.s.",  U"gen.",
        U"gov.",  U"sen.",  U"rep.",  U"rev.",  U"adm.", U"messrs.", U"mt.", U"ph.d.", U"d.c.",  U"jan.",
        U"feb.",  U"mar.",  U"apr.",  U"jun.",  U"jul.", U"aug.",  U"sep.",  U"sept.", U"oct.",  U"nov.",
        U"dec.",  U"ala.",  U"ariz.", U"ark.",  U"calif.", U"colo.", U"conn.", U"del.", U"fla.", U"ga.",
        U"ill.",  U"ind.",  U"kan.",  U"kans.", U"ky.",  U"la.",   U"mass.", U"mich.", U"minn.", U"miss.",
        U"mo.",   U"mont.", U"neb.",  U"nebr.", U"nev.", U"okla.", U"ore.",  U"pa.",   U"tenn.", U"va.",
        U"wash.", U"wis.",  U"md.",   U"etc."};
    const U32 lower = Lower(s);
    if (kCases->count(lower) != 0) {
        return true;
    }
    // A single lowercase letter with a full stop: "a." to "z.".
    return s.size() == 2 && s[1] == U'.' && s[0] >= U'a' && s[0] <= U'z';
}

// One run of non-space characters into pieces, after spaCy's English rules for punctuation.
void SplitChunk(const U32& text, std::size_t begin, std::size_t end, bool* single_quote_open,
                std::vector<Piece>* out) {
    std::vector<Piece> suffixes;
    auto sub = [&] { return text.substr(begin, end - begin); };
    auto alnum = [&](std::size_t i) { return IsAlpha(text[i]) || IsDigit(text[i]); };
    if (end - begin == 2 && In(text[begin], kApostrophes) && (text[begin + 1] == U's' || text[begin + 1] == U'S')) {
        out->push_back(Piece{begin, end, "POS"});  // what is left of "[name](/.../)'s"
        return;
    }
    if (std::all_of(text.begin() + static_cast<std::ptrdiff_t>(begin), text.begin() + static_cast<std::ptrdiff_t>(end),
                    [](char32_t c) { return c == U'-'; })) {
        out->push_back(Piece{begin, end, end - begin == 1 ? ":" : "NFP"});  // a dash on its own, or a rule
        return;
    }
    while (begin < end && !IsSpecialCase(sub())) {
        const char32_t first = text[begin];
        const char32_t last = text[end - 1];
        // Prefixes.
        if (first == U'.' && begin + 1 < end && text[begin + 1] == U'.') {
            std::size_t p = begin;
            while (p < end && text[p] == U'.') {
                ++p;
            }
            out->push_back(Piece{begin, p, "NFP"});
            begin = p;
            continue;
        }
        if (In(first, kOpenQuotes) || first == 0x201D || first == 0x2019) {
            if (first == U'\'' || first == 0x2018) {
                *single_quote_open = true;
            }
            out->push_back(Piece{begin, begin + 1, first == 0x201D ? "''" : "``"});
            ++begin;
            continue;
        }
        if (In(first, kOpenBrackets) || In(first, kCloseBrackets)) {
            out->push_back(Piece{begin, begin + 1, In(first, kOpenBrackets) ? "-LRB-" : "-RRB-"});
            ++begin;
            continue;
        }
        if (In(first, kCurrencySymbols)) {
            out->push_back(Piece{begin, begin + 1, "$"});
            ++begin;
            continue;
        }
        if (In(first, U",:;!?…*&#_<>—–%=§") ||
            (first == U'+' && !(begin + 1 < end && IsDigit(text[begin + 1])))) {
            out->push_back(Piece{begin, begin + 1, PunctTag(first)});
            ++begin;
            continue;
        }
        // Suffixes.
        if (end - begin >= 2 && (text[end - 2] == U'\'' || text[end - 2] == 0x2019) && (last == U's' || last == U'S')) {
            suffixes.push_back(Piece{end - 2, end, "POS"});
            end -= 2;
            continue;
        }
        if (last == U'.') {
            std::size_t p = end;
            while (p > begin && text[p - 1] == U'.') {
                --p;
            }
            if (end - p >= 2) {
                suffixes.push_back(Piece{p, end, "NFP"});
                end = p;
                continue;
            }
            const bool split = end - begin == 1 ||
                               (end - begin >= 2 && (IsDigit(text[end - 2]) || IsLower(text[end - 2]) ||
                                                     !(IsAlpha(text[end - 2]) || text[end - 2] == U'.'))) ||
                               (end - begin >= 3 && IsUpper(text[end - 2]) && IsUpper(text[end - 3]));
            if (!split) {
                break;
            }
            suffixes.push_back(Piece{end - 1, end, "."});
            --end;
            continue;
        }
        if (In(last, kCloseQuotes) || last == 0x201C || last == 0x2018) {
            std::string tag = "''";
            if ((last == U'\'' || last == 0x2019) && !*single_quote_open && end - begin >= 2 &&
                (text[end - 2] == U's' || text[end - 2] == U'S')) {
                tag = "POS";  // a possessive: "the judges' ruling"
            } else if (last == U'\'' || last == 0x2019) {
                *single_quote_open = false;
            }
            suffixes.push_back(Piece{end - 1, end, tag});
            --end;
            continue;
        }
        if (In(last, kCloseBrackets) || In(last, kOpenBrackets)) {
            suffixes.push_back(Piece{end - 1, end, In(last, kCloseBrackets) ? "-RRB-" : "-LRB-"});
            --end;
            continue;
        }
        if (In(last, U",:;!?…*&#_<>—–")) {
            suffixes.push_back(Piece{end - 1, end, PunctTag(last)});
            --end;
            continue;
        }
        break;
    }
    if (begin < end) {
        // Infixes that are punctuation of their own: dashes, ellipses, and , . : between letters.
        std::size_t from = begin;
        const bool special = IsSpecialCase(sub());
        for (std::size_t i = begin + 1; !special && i + 1 < end; ++i) {
            const char32_t c = text[i];
            std::size_t stop = i;
            std::string tag;
            if (c == 0x2026 || (c == U'.' && text[i + 1] == U'.')) {
                while (stop < end && (text[stop] == U'.' || text[stop] == 0x2026)) {
                    ++stop;
                }
                tag = "NFP";
            } else if ((c == 0x2014 || c == 0x2013 || (c == U'-' && text[i + 1] == U'-')) && alnum(i - 1)) {
                while (stop < end && (text[stop] == U'-' || text[stop] == 0x2014 || text[stop] == 0x2013)) {
                    ++stop;
                }
                if (!(stop < end && IsAlpha(text[stop]))) {
                    continue;
                }
                tag = ":";
            } else if ((c == U',' || c == U':') && IsAlpha(text[i - 1]) && IsAlpha(text[i + 1])) {
                stop = i + 1;
                tag = c == U',' ? "," : ":";
            } else if (c == U'.' && IsLower(text[i - 1]) && IsUpper(text[i + 1])) {
                stop = i + 1;
                tag = ".";
            } else {
                continue;
            }
            if (stop >= end) {
                break;
            }
            out->push_back(Piece{from, i, ""});
            out->push_back(Piece{i, stop, tag});
            from = stop;
            i = stop;
        }
        out->push_back(Piece{from, end, ""});
    }
    out->insert(out->end(), suffixes.rbegin(), suffixes.rend());
}

bool IsNumberWord(const U32& lower) {
    static const std::unordered_set<U32>* const kWords = new std::unordered_set<U32>{
        U"one",     U"two",      U"three",    U"four",     U"five",    U"six",       U"seven",   U"eight",
        U"nine",    U"ten",      U"eleven",   U"twelve",   U"thirteen", U"fourteen", U"fifteen", U"sixteen",
        U"seventeen", U"eighteen", U"nineteen", U"twenty", U"thirty",  U"forty",     U"fifty",   U"sixty",
        U"seventy", U"eighty",   U"ninety",   U"hundred",  U"thousand", U"million",  U"billion", U"trillion"};
    return kWords->count(lower) != 0;
}

bool OneOf(const U32& word, std::initializer_list<const char32_t*> list) {
    for (const char32_t* item : list) {
        if (word == item) {
            return true;
        }
    }
    return false;
}

// "that" pointing at a thing ("at that time", "that is why") is stressed; "that" joining clauses
// ("said that he") is not. Without a tagger: the words around it decide.
bool ThatIsDeterminer(const std::vector<Token>& tokens, std::size_t i, const U32& previous) {
    if (i + 1 >= tokens.size()) {
        return true;
    }
    const Token& next = tokens[i + 1];
    if (!next.tag.empty() && next.tag != "POS") {
        return next.tag == "." || next.tag == "," || next.tag == ":";
    }
    if (next.text.empty() || !IsAlpha(next.text[0]) || IsUpper(next.text[0])) {
        return false;
    }
    const U32 word = Lower(next.text);
    const bool starts = previous.empty() || OneOf(previous, {U"and", U"but", U"or", U"whether"});
    if (word == U"is" || word == U"was") {
        return starts;
    }
    static const std::unordered_set<U32>* const kFunction = new std::unordered_set<U32>{
        U"the",   U"a",      U"an",    U"this",    U"these",   U"those",  U"he",      U"she",     U"it",
        U"they",  U"we",     U"i",     U"you",     U"his",     U"her",    U"their",   U"its",     U"our",
        U"my",    U"your",   U"there", U"were",    U"are",     U"had",    U"has",     U"have",    U"would",
        U"could", U"will",   U"can",   U"may",     U"might",   U"should", U"must",    U"did",     U"does",
        U"do",    U"not",    U"no",    U"all",     U"some",    U"any",    U"each",    U"every",   U"both",
        U"many",  U"most",   U"such",  U"in",      U"on",      U"at",     U"of",      U"for",     U"to",
        U"from",  U"by",     U"with",  U"as",      U"if",      U"when",   U"while",   U"after",   U"before",
        U"what",  U"who",    U"which", U"one",     U"two",     U"three",  U"neither", U"either",  U"nothing",
        U"something", U"someone", U"everyone", U"anyone", U"none", U"here", U"now",   U"then",    U"so",
        U"only",  U"even",   U"also",  U"never",   U"always",  U"already", U"still",  U"just",    U"though"};
    if (kFunction->count(word) != 0 || EndsWith(word, U"ed")) {
        return false;
    }
    if (OneOf(word, {U"night", U"day", U"morning", U"evening", U"afternoon", U"time", U"moment", U"year", U"week",
                     U"hour"})) {
        return true;
    }
    return starts || OneOf(previous, {U"in",    U"at",    U"of",     U"on",    U"for",    U"from",   U"by",
                                      U"with",  U"to",    U"after",  U"before", U"about", U"into",   U"during",
                                      U"since", U"until", U"upon",   U"under", U"over",   U"through", U"within",
                                      U"than",  U"against", U"toward", U"towards", U"is", U"was"});
}

// Tags, where misaki reads spaCy's. Punctuation was tagged while splitting. Here: numbers (CD),
// words in capitals (NNP), the few function words misaki asks about, and a guess at verb or noun
// from the word before, for words the dictionary pronounces differently by part of speech.
void TagTokens(std::vector<Token>* tokens, const std::function<bool(const U32&)>& in_gold) {
    U32 previous;  // the last word, lowercase; empty at the start and after punctuation
    for (std::size_t i = 0; i < tokens->size(); ++i) {
        Token& t = (*tokens)[i];
        if (!t.tag.empty()) {
            if (t.tag != "POS" && t.tag != "$") {
                previous.clear();
            }
            continue;
        }
        const U32 lower = Lower(t.text);
        const bool next_is_word =
            i + 1 < tokens->size() && ((*tokens)[i + 1].tag.empty() || (*tokens)[i + 1].tag == "POS");
        const bool has_digit = std::any_of(t.text.begin(), t.text.end(), IsDigit);
        if (has_digit || IsNumberWord(lower)) {
            t.tag = "CD";
        } else if (lower == U"a") {
            t.tag = next_is_word ? "DT" : "NN";
        } else if (lower == U"an" || lower == U"the") {
            t.tag = "DT";
        } else if (lower == U"i") {
            t.tag = "PRP";
        } else if (lower == U"in" || lower == U"vs" || lower == U"vs." || lower == U"by") {
            t.tag = "IN";
        } else if (lower == U"to") {
            t.tag = "TO";
        } else if (lower == U"used") {
            t.tag = OneOf(previous, {U"is", U"are", U"was", U"were", U"be", U"been", U"being", U"am", U"get", U"gets",
                                     U"got", U"getting", U"not"})
                        ? "VBN"
                        : "VBD";
        } else if (lower == U"that") {
            t.tag = ThatIsDeterminer(*tokens, i, previous) ? "DT" : "IN";
        } else if (t.text.size() > 1 && t.text == Upper(t.text) && t.text != lower) {
            // Capitals: an acronym to spell (NNP) or a word written loud. The dictionary decides:
            // an entry in capitals is an acronym, a known lowercase word is a word, and of the
            // rest the short ones are acronyms.
            const bool question = lower == U"who" && previous != U"the";
            if (!question && (in_gold(t.text) || (!in_gold(lower) && t.text.size() <= 5))) {
                t.tag = "NNP";
            }
        } else if (lower == U"read") {
            t.tag = OneOf(previous, {U"to", U"will", U"would", U"can", U"could", U"shall", U"should", U"may", U"might",
                                     U"must", U"cannot", U"not", U"n't", U"did", U"does", U"do", U"please"})
                        ? "VB"
                        : "VBD";
        } else if (EndsWith(lower, U"ed")) {
            t.tag = "VBD";
        } else if (OneOf(previous, {U"to",   U"will", U"would", U"can",   U"could", U"shall", U"should", U"may",
                                    U"might", U"must", U"i",    U"you",   U"we",    U"they",  U"cannot", U"not",
                                    U"n't",  U"did",  U"does",  U"do",    U"let's", U"please", U"who"})) {
            t.tag = "VB";
        } else if (OneOf(previous, {U"the",  U"a",    U"an",   U"this",  U"that", U"these", U"those", U"my",
                                    U"your", U"his",  U"her",  U"its",   U"our",  U"their", U"no",    U"some",
                                    U"any",  U"each", U"every", U"of",   U"in",   U"on",    U"for",   U"with",
                                    U"by",   U"from", U"at",   U"into",  U"under", U"about"})) {
            t.tag = "NN";
        }
        previous = lower;
        if (EndsWith(previous, U"n't") || EndsWith(previous, U"n’t")) {
            previous = U"n't";
        }
    }
}

// ------------------------------------------------------------ the fallback's alphabet

U32 FromEspeak(U32 ps, bool british) {
    static const std::pair<const char32_t*, const char32_t*> kMap[] = {
        {U"ʔˌn̩", U"ʔn"}, {U"ʔn̩", U"ʔn"}, {U"a^ɪ", U"I"}, {U"a^ʊ", U"W"}, {U"d^ʒ", U"ʤ"},
        {U"e^ɪ", U"A"},        {U"t^ʃ", U"ʧ"},       {U"ɔ^ɪ", U"Y"}, {U"ə^l", U"ᵊl"}, {U"ʲo", U"jo"},
        {U"ʲə", U"jə"},        {U"e", U"A"},         {U"ʲ", U""},    {U"ɚ", U"əɹ"},  {U"r", U"ɹ"},
        {U"x", U"k"},          {U"ç", U"k"},         {U"ɐ", U"ə"},   {U"ɬ", U"l"},   {U"̃", U""}};
    for (const auto& [from, to] : kMap) {
        ps = Replace(ps, from, to);
    }
    // A syllabic mark after a sound becomes ᵊ before it.
    for (std::size_t i = 1; i < ps.size(); ++i) {
        if (ps[i] == 0x329 && ps[i - 1] != U' ') {
            ps[i] = ps[i - 1];
            ps[i - 1] = U'ᵊ';
        }
    }
    ps = Without(ps, 0x329);
    if (british) {
        ps = Replace(ps, U"e^ə", U"ɛː");
        ps = Replace(ps, U"iə", U"ɪə");
        ps = Replace(ps, U"ə^ʊ", U"Q");
    } else {
        ps = Replace(ps, U"o^ʊ", U"O");
        ps = Replace(ps, U"ɜːɹ", U"ɜɹ");
        ps = Replace(ps, U"ɜː", U"ɜɹ");
        ps = Replace(ps, U"ɪə", U"iə");
        ps = Without(ps, U'ː');
    }
    ps = Replace(ps, U"o", U"ɔ");
    ps = Replace(ps, U"ɾ", U"T");
    ps = Replace(ps, U"ʔ", U"t");
    return Without(ps, U'^');
}

// ------------------------------------------------------------ the G2P

struct WordGroup {
    std::vector<Token> tokens;
    bool open = false;  // a run that the next token joins when no space separates them
};

class EnglishG2p : public G2p {
   public:
    explicit EnglishG2p(const PhonemizerOptions& options)
        : british_(options.language == "en-gb"),
          lexicon_(options.dictionaries_dir, british_),
          espeak_(LoadEspeak(options.espeak_library, options.espeak_data)) {
        if (options.language != "en-us" && options.language != "en-gb") {
            throw std::runtime_error("unknown language (en-us, en-gb): " + options.language);
        }
    }

    std::vector<G2pToken> Run(std::string_view utf8) override {
        std::vector<Span> spans;
        const U32 text = Preprocess(ToU32(utf8), &spans);
        std::vector<Token> tokens = Tokenize(text, spans);
        tokens = FoldLeft(std::move(tokens));
        std::vector<WordGroup> words = Retokenize(tokens);

        Context ctx;
        for (std::size_t index = words.size(); index-- > 0;) {
            std::vector<Token>& w = words[index].tokens;
            if (w.size() == 1) {
                Token& tk = w[0];
                if (!tk.phonemes) {
                    Set(&tk, lexicon_.Call(tk, &ctx));
                }
                if (!tk.phonemes) {
                    Set(&tk, Fallback(tk));
                }
                ctx = TokenContext(ctx, tk.phonemes, tk);
                continue;
            }
            std::size_t left = 0;
            std::size_t right = w.size();
            bool should_fallback = false;
            while (left < right) {
                const bool taken = std::any_of(w.begin() + static_cast<std::ptrdiff_t>(left),
                                               w.begin() + static_cast<std::ptrdiff_t>(right),
                                               [](const Token& t) { return t.alias || t.phonemes; });
                Token merged;
                Found found;
                if (!taken) {
                    merged = MergeTokens(w, left, right, false);
                    found = lexicon_.Call(merged, &ctx);
                }
                if (found) {
                    w[left].phonemes = found->first;
                    w[left].rating = found->second;
                    for (std::size_t x = left + 1; x < right; ++x) {
                        w[x].phonemes = U32();
                        w[x].rating = found->second;
                    }
                    ctx = TokenContext(ctx, found->first, merged);
                    right = left;
                    left = 0;
                } else if (left + 1 < right) {
                    ++left;
                } else {
                    --right;
                    Token& tk = w[right];
                    if (!tk.phonemes) {
                        if (AllJunk(tk.text)) {
                            tk.phonemes = U32();
                            tk.rating = 3;
                        } else {
                            should_fallback = true;
                            break;
                        }
                    }
                    left = 0;
                }
            }
            if (should_fallback) {
                const Token merged = MergeTokens(w, 0, w.size(), false);
                Set(&w[0], Fallback(merged));
                for (std::size_t j = 1; j < w.size(); ++j) {
                    w[j].phonemes = U32();
                    w[j].rating = w[0].rating;
                }
            } else {
                ResolveTokens(&w);
            }
        }

        std::vector<G2pToken> out;
        for (const WordGroup& group : words) {
            const Token tk = group.tokens.size() == 1 ? group.tokens[0]
                                                      : MergeTokens(group.tokens, 0, group.tokens.size(), true);
            G2pToken token;
            token.text = ToUtf8(tk.text);
            token.space_after = tk.space;
            token.has_phonemes = tk.phonemes.has_value();
            if (tk.phonemes) {
                token.phonemes = Replace(Replace(*tk.phonemes, U"ɾ", U"T"), U"ʔ", U"t");
            }
            const int rating = tk.rating ? *tk.rating : 0;
            token.source = !tk.phonemes         ? "unknown"
                           : tk.phonemes->empty() ? ""
                           : rating == 5          ? "given"
                           : rating == 2          ? "espeak"
                                                  : "dictionary";
            out.push_back(std::move(token));
        }
        return out;
    }

   private:
    static void Set(Token* tk, const Found& found) {
        if (found) {
            tk->phonemes = found->first;
            tk->rating = found->second;
        }
    }

    Found Fallback(const Token& tk) {
        if (!espeak_) {
            return std::nullopt;
        }
        // As phonemizer does: punctuation marks are set aside and put back around what is spoken.
        static constexpr std::u32string_view kMarks = U";:,.!?¡¿—…\"«»“”";
        U32 out;
        U32 run;
        auto flush = [&] {
            if (run.find_first_not_of(U' ') != U32::npos) {
                out += ToU32(espeak_->Ipa(ToUtf8(run), british_));
            }
            run.clear();
        };
        for (char32_t c : tk.text) {
            if (In(c, kMarks)) {
                flush();
                out.push_back(c);
            } else {
                run.push_back(c);
            }
        }
        flush();
        return Found({FromEspeak(out, british_), 2});
    }

    std::vector<Token> Tokenize(const U32& text, const std::vector<Span>& spans) {
        std::vector<Piece> pieces;
        bool single_quote_open = false;
        std::size_t i = 0;
        auto space = [&](std::size_t k) { return text[k] == U' ' || text[k] == U'\t' || text[k] == U'\r' || text[k] == 0xA0; };
        while (i < text.size()) {
            if (space(i)) {
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < text.size() && !space(end)) {
                ++end;
            }
            // A span of given text is cut out whole, whatever touches it.
            std::size_t at = i;
            for (const Span& span : spans) {
                if (span.begin >= at && span.begin < end) {
                    if (span.begin > at) {
                        SplitChunk(text, at, span.begin, &single_quote_open, &pieces);
                    }
                    const std::size_t stop = std::min(span.end, text.size());
                    SplitChunk(text, span.begin, std::min(stop, end), &single_quote_open, &pieces);
                    at = std::min(stop, end);
                    if (stop > end) {
                        // The given text has spaces: take its further words as they come.
                        end = stop;
                        std::size_t p = at;
                        while (p < stop) {
                            if (space(p)) {
                                ++p;
                                continue;
                            }
                            std::size_t q = p;
                            while (q < stop && !space(q)) {
                                ++q;
                            }
                            SplitChunk(text, p, q, &single_quote_open, &pieces);
                            p = q;
                        }
                        at = stop;
                        while (end < text.size() && !space(end)) {
                            ++end;
                        }
                    }
                }
            }
            if (at < end) {
                SplitChunk(text, at, end, &single_quote_open, &pieces);
            }
            i = end;
        }
        std::vector<Token> tokens;
        for (const Piece& piece : pieces) {
            Token t;
            t.text = text.substr(piece.begin, piece.end - piece.begin);
            t.tag = piece.tag;
            t.space = piece.end < text.size() && space(piece.end);
            tokens.push_back(std::move(t));
        }
        TagTokens(&tokens, [this](const U32& word) { return lexicon_.InGold(word); });
        // The features: stress, given phonemes, number flags.
        for (const Span& span : spans) {
            bool first = true;
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                if (pieces[k].begin < span.begin || pieces[k].begin >= span.end) {
                    continue;
                }
                Token& t = tokens[k];
                if (span.feature.kind == Feature::kStress) {
                    t.stress = span.feature.stress;
                } else if (span.feature.kind == Feature::kPhonemes) {
                    t.is_head = first;
                    t.phonemes = first ? span.feature.text : U32();
                    t.rating = 5;
                } else if (span.feature.kind == Feature::kFlags) {
                    t.num_flags = ToUtf8(span.feature.text);
                }
                first = false;
            }
        }
        return tokens;
    }

    static std::vector<Token> FoldLeft(std::vector<Token> tokens) {
        std::vector<Token> out;
        for (Token& tk : tokens) {
            if (!out.empty() && !tk.is_head) {
                std::vector<Token> pair{out.back(), tk};
                out.back() = MergeTokens(pair, 0, 2, true);
            } else {
                out.push_back(std::move(tk));
            }
        }
        return out;
    }

    static bool IsPunctTag(const std::string& tag) {
        return tag == "." || tag == "," || tag == "-LRB-" || tag == "-RRB-" || tag == "``" || tag == "\"\"" ||
               tag == "''" || tag == ":" || tag == "$" || tag == "#" || tag == "NFP";
    }

    static std::vector<WordGroup> Retokenize(const std::vector<Token>& tokens) {
        std::vector<WordGroup> words;
        U32 currency;
        bool has_currency = false;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const Token& token = tokens[i];
            std::vector<Token> tks;
            if (!token.alias && !token.phonemes) {
                for (const U32& piece : Subtokenize(token.text)) {
                    Token t;
                    t.text = piece;
                    t.tag = token.tag;
                    t.num_flags = token.num_flags;
                    t.stress = token.stress;
                    tks.push_back(std::move(t));
                }
            } else {
                tks.push_back(token);
            }
            if (tks.empty()) {
                continue;
            }
            tks.back().space = token.space;
            for (std::size_t j = 0; j < tks.size(); ++j) {
                Token& tk = tks[j];
                const bool letters_only = std::all_of(tk.text.begin(), tk.text.end(), [](char32_t c) {
                    const char32_t l = Lower(c);
                    return l >= 97 && l <= 122;
                });
                if (tk.alias || tk.phonemes) {
                } else if (tk.tag == "$" && CurrencyUnit(tk.text, 0) != nullptr) {
                    currency = tk.text;
                    has_currency = true;
                    tk.phonemes = U32();
                    tk.rating = 4;
                } else if (tk.tag == ":" && (tk.text == U"-" || tk.text == U"–")) {
                    tk.phonemes = U"—";
                    tk.rating = 3;
                } else if (IsPunctTag(tk.tag) && !letters_only) {
                    if (tk.tag == "-LRB-") {
                        tk.phonemes = U"(";
                    } else if (tk.tag == "-RRB-") {
                        tk.phonemes = U")";
                    } else if (tk.tag == "``") {
                        tk.phonemes = U"“";
                    } else if (tk.tag == "''" || tk.tag == "\"\"") {
                        tk.phonemes = U"”";
                    } else {
                        U32 ps;
                        for (char32_t c : tk.text) {
                            if (In(c, kPuncts)) {
                                ps.push_back(c);
                            }
                        }
                        tk.phonemes = ps;
                    }
                    tk.rating = 4;
                } else if (has_currency) {
                    if (tk.tag != "CD") {
                        has_currency = false;
                    } else if (j + 1 == tks.size() && (i + 1 == tokens.size() || tokens[i + 1].tag != "CD")) {
                        tk.currency = currency;
                    }
                } else if (j > 0 && j + 1 < tks.size() && tk.text == U"2" && IsAlpha(tks[j - 1].text.back()) &&
                           IsAlpha(tks[j + 1].text.front())) {
                    tk.alias = U"to";
                }
                if (tk.alias || tk.phonemes) {
                    words.push_back(WordGroup{{tk}, false});
                } else if (!words.empty() && words.back().open && !words.back().tokens.back().space) {
                    tk.is_head = false;
                    words.back().tokens.push_back(tk);
                } else {
                    words.push_back(WordGroup{{tk}, !tk.space});
                }
            }
        }
        return words;
    }

    static Context TokenContext(const Context& ctx, const std::optional<U32>& ps, const Token& token) {
        Context out;
        out.future_vowel = ctx.future_vowel;
        if (ps) {
            for (char32_t c : *ps) {
                if (In(c, kNonQuotePuncts)) {
                    out.future_vowel = std::nullopt;
                    break;
                }
                if (In(c, kVowels)) {
                    out.future_vowel = true;
                    break;
                }
                if (In(c, kConsonants)) {
                    out.future_vowel = false;
                    break;
                }
            }
        }
        out.future_to = token.text == U"to" || token.text == U"To" ||
                        (token.text == U"TO" && (token.tag == "TO" || token.tag == "IN"));
        return out;
    }

    static void ResolveTokens(std::vector<Token>* tokens_ptr) {
        std::vector<Token>& tokens = *tokens_ptr;
        U32 text;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            text += tokens[i].text;
            if (i + 1 < tokens.size() && tokens[i].space) {
                text.push_back(U' ');
            }
        }
        bool kinds[3] = {false, false, false};
        for (char32_t c : text) {
            if (!In(c, kSubtokenJunks)) {
                kinds[IsAlpha(c) ? 0 : IsDigit(c) ? 1 : 2] = true;
            }
        }
        const bool prespace =
            HasChar(text, U' ') || HasChar(text, U'/') || (kinds[0] + kinds[1] + kinds[2]) > 1;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            Token& tk = tokens[i];
            if (!tk.phonemes) {
                if (i + 1 == tokens.size() && tk.text.size() == 1 && In(tk.text[0], kNonQuotePuncts)) {
                    tk.phonemes = tk.text;
                    tk.rating = 3;
                } else if (AllJunk(tk.text)) {
                    tk.phonemes = U32();
                    tk.rating = 3;
                }
            } else if (i > 0) {
                tk.prespace = prespace;
            }
        }
        if (prespace) {
            return;
        }
        struct Item {
            bool primary;
            int weight;
            std::size_t index;
        };
        std::vector<Item> items;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i].phonemes && !tokens[i].phonemes->empty()) {
                items.push_back(Item{HasChar(*tokens[i].phonemes, kPrimary), StressWeight(*tokens[i].phonemes), i});
            }
        }
        if (items.size() == 2 && tokens[items[0].index].text.size() == 1) {
            Token& tk = tokens[items[1].index];
            tk.phonemes = ApplyStress(*tk.phonemes, -0.5);
            return;
        }
        const std::size_t primaries =
            static_cast<std::size_t>(std::count_if(items.begin(), items.end(), [](const Item& x) { return x.primary; }));
        if (items.size() < 2 || primaries <= (items.size() + 1) / 2) {
            return;
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            return std::tie(a.primary, a.weight, a.index) < std::tie(b.primary, b.weight, b.index);
        });
        items.resize(items.size() / 2);
        for (const Item& item : items) {
            Token& tk = tokens[item.index];
            tk.phonemes = ApplyStress(*tk.phonemes, -0.5);
        }
    }

    bool british_;
    Lexicon lexicon_;
    std::unique_ptr<Espeak> espeak_;
};

std::size_t RStripLength(const U32& s) {
    std::size_t n = s.size();
    while (n > 0 && s[n - 1] == U' ') {
        --n;
    }
    return n;
}

U32 TokensToPs(const std::vector<G2pToken>& tokens, std::size_t count) {
    U32 ps;
    for (std::size_t i = 0; i < count; ++i) {
        ps += tokens[i].phonemes;
        if (tokens[i].space_after) {
            ps.push_back(U' ');
        }
    }
    const std::size_t a = ps.find_first_not_of(U' ');
    if (a == U32::npos) {
        return U32();
    }
    return ps.substr(a, RStripLength(ps) - a);
}

// Kokoro's waterfall_last: where to cut a text that is too long, at the best mark before the limit.
std::size_t WaterfallLast(const std::vector<G2pToken>& tokens, std::size_t next_count) {
    for (std::u32string_view marks : {std::u32string_view(U"!.?…"), std::u32string_view(U":;"),
                                      std::u32string_view(U",—")}) {
        std::size_t z = tokens.size();
        for (std::size_t i = tokens.size(); i-- > 0;) {
            if (tokens[i].phonemes.size() == 1 && In(tokens[i].phonemes[0], marks)) {
                z = i;
                break;
            }
        }
        if (z == tokens.size()) {
            continue;
        }
        ++z;
        if (z < tokens.size() && (tokens[z].phonemes == U")" || tokens[z].phonemes == U"”")) {
            ++z;
        }
        if (next_count <= 510 + TokensToPs(tokens, z).size()) {
            return z;
        }
    }
    return tokens.size();
}

}  // namespace

std::vector<Chunk> SplitChunks(const std::vector<G2pToken>& tokens) {
    std::vector<Chunk> chunks;
    std::vector<G2pToken> tks;
    std::size_t pcount = 0;
    auto emit = [&](std::size_t count) {
        Chunk chunk;
        chunk.tokens.assign(tks.begin(), tks.begin() + static_cast<std::ptrdiff_t>(count));
        chunk.phonemes = TokensToPs(tks, count);
        if (chunk.phonemes.size() > 510) {
            chunk.phonemes.resize(510);
        }
        chunks.push_back(std::move(chunk));
    };
    for (const G2pToken& t : tokens) {
        U32 next_ps = t.phonemes;
        if (t.space_after) {
            next_ps.push_back(U' ');
        }
        const std::size_t next_pcount = pcount + RStripLength(next_ps);
        if (next_pcount > 510) {
            const std::size_t z = WaterfallLast(tks, next_pcount);
            emit(z);
            tks.erase(tks.begin(), tks.begin() + static_cast<std::ptrdiff_t>(z));
            pcount = TokensToPs(tks, tks.size()).size();
            if (tks.empty()) {
                const std::size_t a = next_ps.find_first_not_of(U' ');
                next_ps = a == U32::npos ? U32() : next_ps.substr(a);
            }
        }
        tks.push_back(t);
        pcount += next_ps.size();
    }
    if (!tks.empty()) {
        emit(tks.size());
    }
    return chunks;
}

std::vector<std::pair<double, double>> JoinTimestamps(const std::vector<G2pToken>& tokens,
                                                      const std::vector<long>& d) {
    // Durations are in frames of 600 samples; counting half frames lets a space be cut in two.
    constexpr double kDivisor = 80.0;
    std::vector<std::pair<double, double>> times(tokens.size(), {-1.0, -1.0});
    if (tokens.empty() || d.size() < 3) {
        return times;
    }
    long left = 2 * std::max(0L, d[0] - 3);
    long right = left;
    std::size_t i = 1;
    for (std::size_t k = 0; k < tokens.size(); ++k) {
        const G2pToken& t = tokens[k];
        if (i >= d.size() - 1) {
            break;
        }
        if (t.phonemes.empty()) {
            if (t.space_after) {
                ++i;
                left = right + d[i];
                right = left + d[i];
                ++i;
            }
            continue;
        }
        const std::size_t j = i + t.phonemes.size();
        if (j >= d.size()) {
            break;
        }
        times[k].first = static_cast<double>(left) / kDivisor;
        long token_dur = 0;
        for (std::size_t x = i; x < j; ++x) {
            token_dur += d[x];
        }
        const long space_dur = t.space_after ? d[j] : 0;
        left = right + 2 * token_dur + space_dur;
        times[k].second = static_cast<double>(left) / kDivisor;
        right = left + space_dur;
        i = j + (t.space_after ? 1 : 0);
    }
    return times;
}

std::unique_ptr<G2p> MakeEnglishG2p(const PhonemizerOptions& options) {
    return std::make_unique<EnglishG2p>(options);
}

}  // namespace tts::internal
