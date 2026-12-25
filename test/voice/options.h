// Where a voice test finds the pinned model, its voices and the dictionaries.
#ifndef TTS_TEST_VOICE_OPTIONS_H_
#define TTS_TEST_VOICE_OPTIONS_H_

#include "tts/tts.h"

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

/// The file that environment variable names, or "" when the test was not given one.
inline std::string Runfile(const char* variable) {
    const char* value = std::getenv(variable);
    return value == nullptr ? "" : std::string(std::getenv("TEST_SRCDIR")) + "/" + value;
}

inline tts::SynthesizerOptions ModelOptions() {
    const auto folder = [](const char* variable) {
        return std::filesystem::path(Runfile(variable)).parent_path().string();
    };
    tts::SynthesizerOptions options;
    options.model_path = Runfile("TTS_TEST_MODEL");
    options.voices_dir = folder("TTS_TEST_VOICE");
    options.dictionaries_dir = folder("TTS_TEST_US_GOLD");
    options.espeak_library = Runfile("TTS_TEST_ESPEAK_LIBRARY");
    options.espeak_data = folder("TTS_TEST_ESPEAK_PHONTAB");
    options.verify_model = false;  // Bazel has checked it
    return options;
}

inline tts::SpeakOptions Voice(const std::string& name) {
    tts::SpeakOptions options;
    options.voice = name;
    return options;
}

#endif  // TTS_TEST_VOICE_OPTIONS_H_
