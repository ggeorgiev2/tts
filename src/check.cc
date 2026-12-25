#include "tts/check.h"

#include "internal.h"
#include "mark_tags.h"
#include "voice_tags.h"

#include <nlohmann/json.hpp>

#include <string>
#include <unordered_map>

namespace tts {
namespace {

/// Kokoro's phoneme symbols as plain letters, one symbol at a time: enough for a sound-alike
/// comparison to hear what a word given as phonemes says ("ʃˌɪnhwˈɑ" as "shinhwah").
std::string PhonemeLetters(std::string_view phonemes) {
    static const std::unordered_map<char32_t, const char*> letters = {
        {U'ʤ', "j"},  {U'ʧ', "ch"}, {U'ʃ', "sh"}, {U'ʒ', "zh"}, {U'ŋ', "ng"}, {U'θ', "th"},  {U'ð', "th"}, {U'ɡ', "g"},
        {U'W', "ow"}, {U'A', "ay"}, {U'I', "eye"}, {U'O', "oh"}, {U'Y', "oy"}, {U'Q', "oh"},
        {U'ɑ', "ah"}, {U'æ', "a"},  {U'ɪ', "i"},  {U'ɛ', "e"},  {U'ə', "uh"}, {U'ᵊ', "uh"}, {U'ʊ', "oo"}, {U'u', "oo"},
        {U'i', "ee"}, {U'ɔ', "aw"}, {U'ɒ', "o"},  {U'ɜ', "er"}, {U'ɹ', "r"},  {U'ɾ', "t"},  {U'ʌ', "u"}};
    std::string out;
    for (const char32_t c : internal::ToU32(phonemes)) {
        if (c == U'ˈ' || c == U'ˌ' || c == U'ː') {
            continue;  // stress and length
        }
        const auto found = letters.find(c);
        if (found != letters.end()) {
            out += found->second;
        } else {
            out += internal::ToUtf8(std::u32string(1, c));
        }
    }
    return out;
}

}  // namespace

std::string WithoutMarkup(std::string_view spoken, stt::Mishearings* mishearings) {
    std::string out;
    std::size_t at = 0;
    while (at < spoken.size()) {
        // "[word](...)": the brackets hold no bracket, the parentheses follow at once.
        const std::size_t open = spoken.find('[', at);
        const std::size_t close = open == std::string_view::npos ? open : spoken.find(']', open + 1);
        if (close == std::string_view::npos) {
            break;
        }
        const std::size_t end = close + 1 < spoken.size() && spoken[close + 1] == '(' ? spoken.find(')', close + 2)
                                                                                    : std::string_view::npos;
        const std::string_view word = spoken.substr(open + 1, close - open - 1);
        if (end == std::string_view::npos || word.empty() || word.find('[') != std::string_view::npos) {
            out.append(spoken.substr(at, open + 1 - at));
            at = open + 1;
            continue;
        }
        out.append(spoken.substr(at, open - at));
        out.append(word);
        const std::string_view inside = spoken.substr(close + 2, end - close - 2);
        if (mishearings != nullptr && inside.size() > 2 && inside.front() == '/' && inside.back() == '/') {
            // Each word of the link sounds as its share of the phonemes would need a dictionary
            // to tell; a link is one word in practice, and a phrase is keyed by its last word.
            const std::string letters = PhonemeLetters(inside.substr(1, inside.size() - 2));
            const std::size_t space = word.find_last_of(' ');
            const std::string_view last = space == std::string_view::npos ? word : word.substr(space + 1);
            if (!letters.empty() && !stt::CheckWords(last).empty()) {
                mishearings->AddSoundsLike(last, letters);
            }
        }
        at = end + 1;
    }
    out.append(spoken.substr(at));
    return out;
}

SpeechCheck CheckSpeech(stt::Recognizer& recognizer, const stt::Audio& audio, std::string_view spoken,
                        const std::vector<Word>& words, const SpeechCheckOptions& options) {
    stt::CheckOptions check;
    check.mishearings = options.mishearings;
    check.rehear = options.rehear;
    const std::string meant = WithoutMarkup(internal::WithoutMarkTags(internal::WithoutVoiceTags(spoken)), &check.mishearings);
    SpeechCheck out;
    if (stt::CheckWords(meant).size() <= options.unchecked_words) {
        return out;
    }
    for (const Word& word : words) {
        check.meant_times.push_back(stt::Word{word.text, word.start, word.end});
    }
    out.checked = true;
    out.result = stt::CheckAudio(recognizer, audio, meant, check);
    return out;
}

SpeechCheck CheckSpeech(stt::Recognizer& recognizer, const Speech& speech, std::string_view spoken,
                        const SpeechCheckOptions& options) {
    stt::Audio audio;
    audio.samples = speech.samples;
    audio.sample_rate = speech.sample_rate;
    return CheckSpeech(recognizer, audio, spoken, speech.words, options);
}

std::string ToJson(const SpeechCheck& check) {
    nlohmann::ordered_json out;
    out["checked"] = check.checked;
    if (check.checked) {
        const nlohmann::ordered_json result = nlohmann::ordered_json::parse(stt::ToJson(check.result));
        out.update(result);
    } else {
        out["ok"] = true;
    }
    return out.dump();
}

}  // namespace tts
