#include "tts/tts.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace tts {
namespace {

constexpr double kPi = 3.14159265358979323846;

// In-place radix-2 Cooley-Tukey FFT. Size must be a power of 2.
void Fft(std::vector<std::complex<double>>& a) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (std::size_t j = 0; j < len / 2; ++j) {
                const std::complex<double> u = a[i + j];
                const std::complex<double> v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

double SpectralCentroidHz(const std::vector<float>& samples, int sample_rate) {
    if (samples.empty() || sample_rate <= 0) {
        return 0.0;
    }
    constexpr std::size_t kFftSize = 2048;
    constexpr std::size_t kHop = 1024;
    std::vector<double> window(kFftSize);
    for (std::size_t i = 0; i < kFftSize; ++i) {
        window[i] = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(kFftSize - 1)));
    }

    std::vector<double> avg_mag(kFftSize / 2 + 1, 0.0);
    std::vector<std::complex<double>> buf(kFftSize);
    std::size_t frames = 0;

    for (std::size_t pos = 0; pos < samples.size(); pos += kHop) {
        for (std::size_t i = 0; i < kFftSize; ++i) {
            const double s = (pos + i < samples.size()) ? static_cast<double>(samples[pos + i]) : 0.0;
            buf[i] = std::complex<double>(s * window[i], 0.0);
        }
        Fft(buf);
        for (std::size_t k = 0; k <= kFftSize / 2; ++k) {
            avg_mag[k] += std::abs(buf[k]);
        }
        ++frames;
        if (pos + kFftSize >= samples.size()) {
            break;
        }
    }
    if (frames == 0) {
        return 0.0;
    }

    double weighted = 0.0;
    double total = 0.0;
    const double bin_hz = static_cast<double>(sample_rate) / static_cast<double>(kFftSize);
    for (std::size_t k = 1; k <= kFftSize / 2; ++k) {
        weighted += avg_mag[k] * (static_cast<double>(k) * bin_hz);
        total += avg_mag[k];
    }
    return total > 1e-12 ? weighted / total : 0.0;
}

}  // namespace

VoiceMetrics MeasureAudio(const std::vector<float>& samples, int sample_rate,
                          const std::vector<Word>& words) {
    VoiceMetrics out;
    if (samples.empty() || sample_rate <= 0) {
        return out;
    }

    // Boersma (1993) normalized autocorrelation pitch & HNR tracker (40 ms Hann frames, 10 ms hop).
    constexpr double kMinPitchHz = 75.0;
    constexpr double kMaxPitchHz = 600.0;
    constexpr double kVoicingThreshold = 0.45;
    constexpr double kSilenceRms = 0.01;  // -40 dBFS

    const auto frame_len = static_cast<std::size_t>(std::lround(0.040 * sample_rate));
    const auto hop = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(0.010 * sample_rate)));
    const auto lag_min = std::max<std::size_t>(1, static_cast<std::size_t>(std::floor(sample_rate / kMaxPitchHz)));
    const auto lag_max = std::min(frame_len / 2, static_cast<std::size_t>(std::ceil(sample_rate / kMinPitchHz)));

    if (samples.size() >= frame_len && lag_min < lag_max) {
        std::vector<double> win(frame_len);
        for (std::size_t i = 0; i < frame_len; ++i) {
            win[i] = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(frame_len - 1)));
        }
        // Normalized window autocorrelation r_w(tau) to remove windowing attenuation bias.
        std::vector<double> rw(lag_max + 2, 1.0);
        double rw0 = 0.0;
        for (std::size_t i = 0; i < frame_len; ++i) {
            rw0 += win[i] * win[i];
        }
        for (std::size_t lag = 1; lag <= lag_max + 1; ++lag) {
            double s = 0.0;
            for (std::size_t i = 0; i + lag < frame_len; ++i) {
                s += win[i] * win[i + lag];
            }
            rw[lag] = std::max(s / rw0, 1e-6);
        }

        std::vector<double> pitches;
        std::vector<double> hnrs;
        std::vector<double> frame(frame_len);
        std::vector<double> r(lag_max + 2, 0.0);

        for (std::size_t pos = 0; pos + frame_len <= samples.size(); pos += hop) {
            double mean = 0.0;
            double sq = 0.0;
            for (std::size_t i = 0; i < frame_len; ++i) {
                const double s = static_cast<double>(samples[pos + i]);
                mean += s;
                sq += s * s;
            }
            const double rms = std::sqrt(sq / static_cast<double>(frame_len));
            if (rms < kSilenceRms) {
                continue;
            }
            mean /= static_cast<double>(frame_len);
            double r0 = 0.0;
            for (std::size_t i = 0; i < frame_len; ++i) {
                frame[i] = (static_cast<double>(samples[pos + i]) - mean) * win[i];
                r0 += frame[i] * frame[i];
            }
            if (r0 <= 1e-12) {
                continue;
            }

            for (std::size_t lag = lag_min; lag <= lag_max; ++lag) {
                double acc = 0.0;
                for (std::size_t i = 0; i + lag < frame_len; ++i) {
                    acc += frame[i] * frame[i + lag];
                }
                r[lag] = std::min(1.0, (acc / r0) / rw[lag]);
            }

            // Pick best local maximum using Boersma (1993) octave cost (0.01/octave) so
            // subharmonic lags (2*T, 3*T) do not beat the true fundamental lag T.
            constexpr double kOctaveCost = 0.01;
            std::size_t best_lag = 0;
            double best_score = -1e9;
            double best_r = -1.0;
            for (std::size_t lag = lag_min; lag <= lag_max; ++lag) {
                const bool is_peak =
                    (lag == lag_min || r[lag] >= r[lag - 1]) &&
                    (lag == lag_max || r[lag] >= r[lag + 1]);
                if (!is_peak || r[lag] < kVoicingThreshold) {
                    continue;
                }
                const double score = r[lag] - kOctaveCost * std::log2(static_cast<double>(lag) / static_cast<double>(lag_min));
                if (score > best_score) {
                    best_score = score;
                    best_lag = lag;
                    best_r = r[lag];
                }
            }

            if (best_lag == 0 || best_r < kVoicingThreshold) {
                continue;
            }

            // Parabolic interpolation around best_lag for sub-sample pitch precision.
            double refined_lag = static_cast<double>(best_lag);
            double refined_r = best_r;
            if (best_lag > lag_min && best_lag < lag_max) {
                const double ym = r[best_lag - 1];
                const double y0 = r[best_lag];
                const double yp = r[best_lag + 1];
                const double denom = 2.0 * (ym - 2.0 * y0 + yp);
                if (std::abs(denom) > 1e-12) {
                    const double delta = std::clamp((ym - yp) / denom, -0.5, 0.5);
                    refined_lag += delta;
                    refined_r = y0 - 0.25 * (ym - yp) * delta;
                }
            }

            const double f0 = static_cast<double>(sample_rate) / refined_lag;
            if (f0 >= kMinPitchHz && f0 <= kMaxPitchHz) {
                pitches.push_back(f0);
                const double clamped_r = std::clamp(refined_r, 1e-4, 0.9999);
                hnrs.push_back(10.0 * std::log10(clamped_r / (1.0 - clamped_r)));
            }
        }

        if (!pitches.empty()) {
            std::sort(pitches.begin(), pitches.end());
            const std::size_t mid = pitches.size() / 2;
            out.pitch_hz = (pitches.size() % 2 == 1)
                               ? pitches[mid]
                               : 0.5 * (pitches[mid - 1] + pitches[mid]);
        }
        if (!hnrs.empty()) {
            double sum = 0.0;
            for (double h : hnrs) {
                sum += h;
            }
            out.hnr_db = sum / static_cast<double>(hnrs.size());
        }
    }

    out.brightness_hz = SpectralCentroidHz(samples, sample_rate);

    if (!words.empty()) {
        const double spoken = words.back().end - words.front().start;
        if (spoken > 0.0) {
            out.pace_wpm = static_cast<double>(words.size()) / spoken * 60.0;
        }
    }

    return out;
}

VoiceMetrics MeasureSpeech(const Speech& speech) {
    return MeasureAudio(speech.samples, speech.sample_rate, speech.words);
}

}  // namespace tts
