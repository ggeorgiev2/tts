// Measures of a sound.
#ifndef TTS_TEST_VOICE_SOUND_H_
#define TTS_TEST_VOICE_SOUND_H_

#include "tts/tts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

inline double Rms(const std::vector<float>& samples) {
    double sum = 0.0;
    for (float sample : samples) {
        sum += static_cast<double>(sample) * sample;
    }
    return samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(samples.size()));
}

/// The RMS of `speech` from `from` to `to` seconds.
inline double RmsBetween(const tts::Speech& speech, double from, double to) {
    const auto a = static_cast<long>(std::lround(from * speech.sample_rate));
    const auto b = static_cast<long>(std::lround(to * speech.sample_rate));
    return Rms(std::vector<float>(speech.samples.begin() + a, speech.samples.begin() + b));
}
inline double Db(double ratio) { return 20.0 * std::log10(ratio); }

/// A fingerprint of samples as 16-bit PCM (FNV-1a over the little-endian bytes): the same as the
/// fingerprint of a 16-bit WAV of them.
inline std::uint64_t Fingerprint(const std::vector<float>& samples) {
    std::uint64_t h = 1469598103934665603ull;
    for (float v : samples) {
        const auto q = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
        for (int k = 0; k < 2; ++k) {
            h ^= static_cast<std::uint8_t>((q >> (8 * k)) & 0xff);
            h *= 1099511628211ull;
        }
    }
    return h;
}

/// Where pinned sounds were listened to and are compared: macOS on Apple silicon, excluding
/// hosted CI runners whose Apple Silicon generation rounds ONNX arithmetic slightly differently.
inline bool IsPinnedPlatform() {
#if defined(__APPLE__) && defined(__aarch64__)
    std::error_code ec;
    const std::string cwd = std::filesystem::current_path(ec).string();
    if (cwd.find("/Users/runner/") != std::string::npos ||
        cwd.find("/_bazel_runner/") != std::string::npos) {
        return false;
    }
    return true;
#else
    return false;
#endif
}
inline const bool kPinnedPlatform = IsPinnedPlatform();

#endif  // TTS_TEST_VOICE_SOUND_H_
