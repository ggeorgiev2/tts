// The text requests of batch mode, shared by `tts` and `tts-text`: one JSON object in, one out.
#ifndef TTS_APP_TEXT_OPS_H_
#define TTS_APP_TEXT_OPS_H_

#include "tts/text.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace text_ops {

const char kUsage[] =
    R"(                             {"op": "lexicon", "entries": [{"word", "say" | "phonemes", "lang"}]}  ->  {"ok", "entries"}
                               (the caller's words, for every "text" request after it)
                             {"op": "text", "text", "language", "say": [{"pos", "len", "with"}]}
                               ->  {"ok", "spoken", "steps", "mapping"}  (positions count code points)
                             {"op": "handle", "handle"}  ->  {"ok", "reading"}
                             {"op": "handles", "text"}  ->  {"ok", "handles"}
                             {"op": "number", "n", "form": "cardinal" | "ordinal" | "year"}  ->  {"ok", "words"}
)";

/// What lasts from one request to the next.
struct Session {
    std::string words_dir;
    std::vector<tts::LexiconEntry> lexicon;
};

inline std::vector<tts::LexiconEntry> LexiconFromJson(const nlohmann::json& entries) {
    std::vector<tts::LexiconEntry> out;
    for (const auto& entry : entries) {
        tts::LexiconEntry made;
        made.word = entry.at("word").get<std::string>();
        made.say = entry.contains("say") && entry["say"].is_string() ? entry["say"].get<std::string>() : "";
        made.phonemes = entry.contains("phonemes") && entry["phonemes"].is_string() ? entry["phonemes"].get<std::string>() : "";
        made.language = entry.contains("lang") && entry["lang"].is_string() ? entry["lang"].get<std::string>() : "en";
        out.push_back(std::move(made));
    }
    return out;
}

/// A lexicon file: a JSON list of entries, or {"entries": [...]}.
inline std::vector<tts::LexiconEntry> LexiconFromFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("cannot open " + path);
    }
    const nlohmann::json json = nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    return LexiconFromJson(json.is_array() ? json : json.at("entries"));
}

/// The byte offset of code point `at` in `text` (its end when `at` is past it).
inline std::size_t ByteOffset(const std::string& text, std::size_t at) {
    std::size_t i = 0;
    while (i < text.size() && at > 0) {
        ++i;
        while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) {
            ++i;
        }
        --at;
    }
    if (at > 0) {
        throw std::runtime_error("a say entry leaves the text");
    }
    return i;
}

inline tts::SpeechText Filter(const std::string& text, const std::string& language, const nlohmann::json& say,
                              const Session& session) {
    tts::SpeechTextOptions options;
    options.language = language;
    options.lexicon = session.lexicon;
    options.words_dir = session.words_dir;
    for (const auto& entry : say) {
        const std::size_t begin = ByteOffset(text, entry.at("pos").get<std::size_t>());
        const std::size_t end = ByteOffset(text, entry.at("pos").get<std::size_t>() + entry.at("len").get<std::size_t>());
        options.say.push_back(tts::Replacement{begin, end - begin, entry.at("with").get<std::string>()});
    }
    return tts::ToSpeechText(text, options);
}

/// The answer to a text request, or nothing when `op` is not one of them.
inline std::optional<nlohmann::ordered_json> Answer(const std::string& op, const nlohmann::json& request,
                                                    Session* session) {
    nlohmann::ordered_json answer;
    if (op == "lexicon") {
        session->lexicon = LexiconFromJson(request.at("entries"));
        answer["ok"] = true;
        answer["entries"] = session->lexicon.size();
    } else if (op == "text") {
        const tts::SpeechText made = Filter(request.at("text").get<std::string>(), request.value("language", "en"),
                                            request.value("say", nlohmann::json::array()), *session);
        answer["ok"] = true;
        answer.update(nlohmann::ordered_json::parse(tts::ToJson(made)));
    } else if (op == "handle") {
        answer["ok"] = true;
        answer["reading"] = tts::HandleReading(request.at("handle").get<std::string>(), session->words_dir);
    } else if (op == "handles") {
        answer["ok"] = true;
        answer["handles"] = tts::Handles(request.at("text").get<std::string>());
    } else if (op == "number") {
        const auto n = request.at("n").get<std::uint64_t>();
        const std::string form = request.value("form", "cardinal");
        answer["ok"] = true;
        answer["words"] = form == "ordinal" ? tts::OrdinalInWords(n) : form == "year" ? tts::YearInWords(n) : tts::NumberInWords(n);
    } else {
        return std::nullopt;
    }
    return answer;
}

}  // namespace text_ops

#endif  // TTS_APP_TEXT_OPS_H_
