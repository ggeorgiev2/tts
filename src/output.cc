#include "internal.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace tts {
namespace {

void Put(std::string* out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out->push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

std::string VttTime(double seconds) {
    const long ms = std::lround(std::max(0.0, seconds) * 1000.0);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%02ld:%02ld:%02ld.%03ld", ms / 3600000, (ms / 60000) % 60,
                  (ms / 1000) % 60, ms % 1000);
    return buffer;
}

double Round3(double value) { return std::round(value * 1000.0) / 1000.0; }

}  // namespace

std::string ToWav(const Speech& speech, bool float32) {
    const std::uint32_t width = float32 ? 4 : 2;
    const auto data_bytes = static_cast<std::uint32_t>(speech.samples.size() * width);
    std::string out;
    out.reserve(44 + data_bytes);
    out += "RIFF";
    Put(&out, 36 + data_bytes, 4);
    out += "WAVEfmt ";
    Put(&out, 16, 4);
    Put(&out, float32 ? 3 : 1, 2);  // IEEE float or PCM
    Put(&out, 1, 2);                // mono
    Put(&out, static_cast<std::uint32_t>(speech.sample_rate), 4);
    Put(&out, static_cast<std::uint32_t>(speech.sample_rate) * width, 4);
    Put(&out, width, 2);
    Put(&out, width * 8, 2);
    out += "data";
    Put(&out, data_bytes, 4);
    for (float sample : speech.samples) {
        if (float32) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &sample, sizeof(bits));
            Put(&out, bits, 4);
        } else {
            const long value = std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f);
            Put(&out, static_cast<std::uint32_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(value))), 2);
        }
    }
    return out;
}

std::string ToJson(const Speech& speech) {
    nlohmann::ordered_json words = nlohmann::ordered_json::array();
    for (const Word& word : speech.words) {
        words.push_back({{"text", word.text}, {"start", Round3(word.start)}, {"end", Round3(word.end)}});
    }
    nlohmann::ordered_json holds = nlohmann::ordered_json::array();
    for (const Hold& hold : speech.holds) {
        holds.push_back({{"word", hold.word},
                         {"text", hold.text},
                         {"own_seconds", Round3(hold.own_seconds)},
                         {"seconds", Round3(hold.seconds)},
                         {"factor", std::round(hold.factor * 100.0) / 100.0},
                         {"clamped", hold.clamped}});
    }
    nlohmann::ordered_json skips = nlohmann::ordered_json::array();
    for (const Skip& skip : speech.skips) {
        nlohmann::ordered_json one = {{"text", skip.text},
                                      {"type", skip.type},
                                      {"word", skip.word},
                                      {"repetitions", skip.repetitions},
                                      {"skipped_words", skip.skipped_words},
                                      {"place", skip.place},
                                      {"start", Round3(skip.start)},
                                      {"end", Round3(skip.end)},
                                      {"phonemes", skip.phonemes}};
        if (!skip.hesitation.empty()) {
            one["hesitation"] = {{"say", skip.hesitation},
                                 {"start", Round3(skip.hesitation_start)},
                                 {"end", Round3(skip.hesitation_end)},
                                 {"own_seconds", Round3(skip.own_seconds)},
                                 {"seconds", Round3(skip.seconds)},
                                 {"factor", std::round(skip.factor * 100.0) / 100.0}};
        }
        if (skip.repetitions_auto) {
            one["auto"] = {{"target_seconds", Round3(skip.target_seconds)},
                           {"repetition_seconds", Round3(skip.repetition_seconds)},
                           {"exact", std::round(skip.exact_repetitions * 100.0) / 100.0}};
        }
        if (skip.pause_before_end > skip.pause_before_start) {
            one["pause_before"] = {{"start", Round3(skip.pause_before_start)}, {"end", Round3(skip.pause_before_end)}};
        }
        if (skip.pause_end > skip.pause_start) {
            one["pause"] = {{"start", Round3(skip.pause_start)}, {"end", Round3(skip.pause_end)}};
        }
        one["filler"] = {{"start", Round3(skip.filler_start)}, {"end", Round3(skip.filler_end)}};
        skips.push_back(one);
    }
    nlohmann::ordered_json json = {
        {"seconds", Round3(speech.Seconds())},
        {"sample_rate", speech.sample_rate},
        {"words", words},
        {"phonemes", speech.phonemes},
        {"identity",
         {{"engine", speech.identity.engine},
          {"engine_version", speech.identity.engine_version},
          {"model", speech.identity.model},
          {"model_sha256", speech.identity.model_sha256},
          {"settings", speech.identity.settings},
          {"voice", speech.identity.voice}}},
    };
    if (!speech.holds.empty()) {
        json["holds"] = holds;
    }
    if (!speech.skips.empty()) {
        json["skips"] = skips;
    }
    return json.dump(2) + "\n";
}

std::string ToWebVtt(const Speech& speech) {
    std::string out = "WEBVTT\n";
    for (const Word& word : speech.words) {
        std::string text;
        for (char c : word.text) {
            text += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
        }
        out += "\n" + VttTime(word.start) + " --> " + VttTime(std::max(word.end, word.start)) + "\n" + text + "\n";
    }
    return out;
}

}  // namespace tts
