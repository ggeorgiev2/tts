#include "tts/tts.h"

#include "skip_times.h"

#include <lame.h>

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_FLOAT_OUTPUT
#include <dr_mp3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <utility>
#include <vector>

namespace tts {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
};

void ApplyBiquad(const Biquad& q, std::vector<double>* x) {
    double z1 = 0.0;
    double z2 = 0.0;
    for (double& s : *x) {
        const double y = q.b0 * s + z1;
        z1 = q.b1 * s - q.a1 * y + z2;
        z2 = q.b2 * s - q.a2 * y;
        s = y;
    }
}

// ITU-R BS.1770-4 K-weighting stage 1 (high-shelf pre-filter) for arbitrary sample rate.
Biquad MakeKWeightShelf(int sample_rate) {
    constexpr double f0 = 1681.9744509555319;
    constexpr double G = 3.99984385397;
    constexpr double Q = 0.7071752369554193;
    const double K = std::tan(kPi * f0 / static_cast<double>(sample_rate));
    const double Vh = std::pow(10.0, G / 20.0);
    const double Vb = std::pow(Vh, 0.499666774155);
    const double a0 = 1.0 + K / Q + K * K;
    Biquad q;
    q.b0 = (Vh + Vb * K / Q + K * K) / a0;
    q.b1 = 2.0 * (K * K - Vh) / a0;
    q.b2 = (Vh - Vb * K / Q + K * K) / a0;
    q.a1 = 2.0 * (K * K - 1.0) / a0;
    q.a2 = (1.0 - K / Q + K * K) / a0;
    return q;
}

// ITU-R BS.1770-4 K-weighting stage 2 (RLB high-pass filter) for arbitrary sample rate.
Biquad MakeKWeightHighPass(int sample_rate) {
    constexpr double f0 = 38.13547087613982;
    constexpr double Q = 0.5003270373253953;
    const double K = std::tan(kPi * f0 / static_cast<double>(sample_rate));
    const double a0 = 1.0 + K / Q + K * K;
    Biquad q;
    q.b0 = 1.0 / a0;
    q.b1 = -2.0 / a0;
    q.b2 = 1.0 / a0;
    q.a1 = 2.0 * (K * K - 1.0) / a0;
    q.a2 = (1.0 - K / Q + K * K) / a0;
    return q;
}

// Modified Bessel function of the first kind, order 0 (for Kaiser window).
double BesselI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    const double half = x * 0.5;
    for (int k = 1; k <= 25; ++k) {
        term *= (half / k) * (half / k);
        sum += term;
        if (term < 1e-12 * sum) {
            break;
        }
    }
    return sum;
}

// 4-phase polyphase FIR table for 4x oversampled true-peak measurement (12 taps per phase).
const std::array<std::array<double, 12>, 4>& TruePeakPolyphase() {
    static const auto table = [] {
        std::array<std::array<double, 12>, 4> phases{};
        constexpr int kPhases = 4;
        constexpr int kTapsPerPhase = 12;
        constexpr int kTotal = kPhases * kTapsPerPhase;  // 48
        constexpr double kBeta = 5.0;
        const double inv_i0 = 1.0 / BesselI0(kBeta);
        const double center = 0.5 * static_cast<double>(kTotal - 1);

        for (int p = 0; p < kPhases; ++p) {
            double sum = 0.0;
            for (int k = 0; k < kTapsPerPhase; ++k) {
                const int n = k * kPhases + p;
                const double x = static_cast<double>(n) - center;
                const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(kPi * x / kPhases) / (kPi * x / kPhases);
                const double r = (static_cast<double>(n) - center) / center;
                const double win = BesselI0(kBeta * std::sqrt(std::max(0.0, 1.0 - r * r))) * inv_i0;
                phases[p][k] = sinc * win;
                sum += phases[p][k];
            }
            for (int k = 0; k < kTapsPerPhase; ++k) {
                phases[p][k] /= sum;
            }
        }
        return phases;
    }();
    return table;
}

// Shorten internal pauses longer than max_pause_seconds down to max_pause_seconds.
void TightenPauses(Speech* speech, double max_pause_seconds, double pause_level_db) {
    if (max_pause_seconds <= 0.0 || speech->samples.empty() || speech->sample_rate <= 0) {
        return;
    }
    const double sr = static_cast<double>(speech->sample_rate);
    const auto win = static_cast<std::size_t>(0.02 * sr);
    if (win == 0 || speech->samples.size() < 2 * win) {
        return;
    }
    const std::size_t frames = speech->samples.size() / win;
    const float threshold = static_cast<float>(std::pow(10.0, pause_level_db / 20.0));

    std::vector<bool> loud(frames, false);
    std::size_t first = frames;
    std::size_t last = 0;
    std::size_t sounding_count = 0;
    for (std::size_t f = 0; f < frames; ++f) {
        float peak = 0.0f;
        const std::size_t base = f * win;
        for (std::size_t i = 0; i < win; ++i) {
            peak = std::max(peak, std::abs(speech->samples[base + i]));
        }
        if (peak > threshold) {
            loud[f] = true;
            if (first == frames) {
                first = f;
            }
            last = f;
            ++sounding_count;
        }
    }
    if (sounding_count < 2) {
        return;
    }

    const auto keep = static_cast<std::size_t>(max_pause_seconds * sr);
    std::vector<std::pair<std::size_t, std::size_t>> cuts;
    std::size_t run_start = frames;
    for (std::size_t f = first; f <= last; ++f) {
        if (!loud[f]) {
            if (run_start == frames) {
                run_start = f;
            }
            continue;
        }
        if (run_start != frames) {
            const std::size_t begin = run_start * win;
            const std::size_t end = f * win;
            if (end - begin > keep) {
                const std::size_t half = keep / 2;
                cuts.emplace_back(begin + half, end - (keep - half));
            }
            run_start = frames;
        }
    }
    if (cuts.empty()) {
        return;
    }

    std::vector<float> out;
    out.reserve(speech->samples.size());
    std::size_t at = 0;
    for (const auto& [begin, end] : cuts) {
        out.insert(out.end(), speech->samples.begin() + static_cast<std::ptrdiff_t>(at),
                   speech->samples.begin() + static_cast<std::ptrdiff_t>(begin));
        at = end;
    }
    out.insert(out.end(), speech->samples.begin() + static_cast<std::ptrdiff_t>(at), speech->samples.end());
    speech->samples = std::move(out);

    const auto move_time = [&](double t) {
        std::size_t shift = 0;
        const double sample_pos = t * sr;
        for (const auto& [begin, end] : cuts) {
            if (static_cast<double>(end) <= sample_pos) {
                shift += (end - begin);
            }
        }
        return std::max(0.0, t - static_cast<double>(shift) / sr);
    };

    const double duration = speech->Seconds();
    for (Word& w : speech->words) {
        w.start = std::clamp(move_time(w.start), 0.0, duration);
        w.end = std::clamp(move_time(w.end), w.start, duration);
    }
    for (Skip& skip : speech->skips) {
        for (double* t : internal::SkipTimes(&skip)) {
            *t = std::clamp(move_time(*t), 0.0, duration);
        }
    }
}

// Trim leading and trailing silence down to edge_silence_seconds.
void TrimEdgeSilence(Speech* speech, double edge_silence_seconds, double edge_level_db) {
    if (edge_silence_seconds < 0.0 || speech->samples.empty() || speech->sample_rate <= 0) {
        return;
    }
    const double sr = static_cast<double>(speech->sample_rate);
    const float threshold = static_cast<float>(std::pow(10.0, edge_level_db / 20.0));
    const std::size_t n = speech->samples.size();
    std::size_t first = n;
    std::size_t last = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::abs(speech->samples[i]) > threshold) {
            if (first == n) {
                first = i;
            }
            last = i;
        }
    }
    if (first == n) {
        return;
    }
    const auto pad = static_cast<std::size_t>(edge_silence_seconds * sr);
    const std::size_t start = first > pad ? first - pad : 0;
    const std::size_t end = std::min(n, last + pad);
    if (start >= end) {
        return;
    }

    speech->samples = std::vector<float>(speech->samples.begin() + static_cast<std::ptrdiff_t>(start),
                                         speech->samples.begin() + static_cast<std::ptrdiff_t>(end));
    const double cut = static_cast<double>(start) / sr;
    const double duration = speech->Seconds();
    for (Word& w : speech->words) {
        w.start = std::clamp(w.start - cut, 0.0, duration);
        w.end = std::clamp(w.end - cut, w.start, duration);
    }
    for (Skip& skip : speech->skips) {
        for (double* t : internal::SkipTimes(&skip)) {
            *t = std::clamp(*t - cut, 0.0, duration);
        }
    }
}

// Lookahead limiter: O(N) sliding window minimum (2*width+1) smoothed by uniform average (width+1).
std::vector<float> LookaheadLimit(const std::vector<float>& audio, int sample_rate, double ceiling,
                                  double lookahead_seconds) {
    const std::size_t n = audio.size();
    if (n == 0) {
        return {};
    }
    const std::size_t width = std::max<std::size_t>(1, static_cast<std::size_t>(sample_rate * lookahead_seconds));

    std::vector<double> need(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double mag = std::max(static_cast<double>(std::abs(audio[i])), 1e-9);
        need[i] = std::min(1.0, ceiling / mag);
    }

    // Sliding window minimum of width 2*width+1 centered at i (clamped at boundaries).
    std::vector<double> held(n);
    std::deque<std::ptrdiff_t> dq;
    const std::ptrdiff_t w = static_cast<std::ptrdiff_t>(width);
    const std::ptrdiff_t nn = static_cast<std::ptrdiff_t>(n);
    auto at_clamped = [&](std::ptrdiff_t idx) -> double {
        if (idx < 0) return need[0];
        if (idx >= nn) return need[n - 1];
        return need[static_cast<std::size_t>(idx)];
    };

    for (std::ptrdiff_t idx = -w; idx < nn + w; ++idx) {
        const double val = at_clamped(idx);
        while (!dq.empty() && at_clamped(dq.back()) >= val) {
            dq.pop_back();
        }
        dq.push_back(idx);
        const std::ptrdiff_t center = idx - w;
        if (center >= 0 && center < nn) {
            while (!dq.empty() && dq.front() < center - w) {
                dq.pop_front();
            }
            held[static_cast<std::size_t>(center)] = at_clamped(dq.front());
        }
    }

    // Uniform filter of size (width + 1) centered at i (clamped at boundaries).
    const std::ptrdiff_t ulen = w + 1;
    const std::ptrdiff_t half_left = ulen / 2;
    const std::ptrdiff_t half_right = ulen - 1 - half_left;
    auto held_clamped = [&](std::ptrdiff_t idx) -> double {
        if (idx < 0) return held[0];
        if (idx >= nn) return held[n - 1];
        return held[static_cast<std::size_t>(idx)];
    };

    double running = 0.0;
    for (std::ptrdiff_t k = -half_left; k <= half_right; ++k) {
        running += held_clamped(k);
    }

    std::vector<float> out(n);
    for (std::ptrdiff_t i = 0; i < nn; ++i) {
        const double avg = running / static_cast<double>(ulen);
        const double g = std::min(avg, need[static_cast<std::size_t>(i)]);
        out[static_cast<std::size_t>(i)] = static_cast<float>(static_cast<double>(audio[static_cast<std::size_t>(i)]) * g);
        running += held_clamped(i + half_right + 1) - held_clamped(i - half_left);
    }
    return out;
}

}  // namespace

double IntegratedLoudnessLufs(const std::vector<float>& samples, int sample_rate) {
    if (samples.empty() || sample_rate <= 0) {
        return -70.0;
    }
    std::vector<double> filtered(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        filtered[i] = static_cast<double>(samples[i]);
    }
    ApplyBiquad(MakeKWeightShelf(sample_rate), &filtered);
    ApplyBiquad(MakeKWeightHighPass(sample_rate), &filtered);

    const auto block = static_cast<std::size_t>(std::lround(0.4 * sample_rate));
    const auto hop = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(0.1 * sample_rate)));

    if (filtered.size() < block) {
        double sum = 0.0;
        for (double v : filtered) {
            sum += v * v;
        }
        const double mean_sq = sum / static_cast<double>(filtered.size());
        if (mean_sq <= 1e-12) {
            return -70.0;
        }
        return std::max(-70.0, -0.691 + 10.0 * std::log10(mean_sq));
    }

    // Prefix sums of squared K-weighted samples for O(N) block energy.
    std::vector<double> prefix(filtered.size() + 1, 0.0);
    for (std::size_t i = 0; i < filtered.size(); ++i) {
        prefix[i + 1] = prefix[i] + filtered[i] * filtered[i];
    }

    std::vector<double> z_blocks;
    std::vector<double> l_blocks;
    for (std::size_t start = 0; start + block <= filtered.size(); start += hop) {
        const double z = (prefix[start + block] - prefix[start]) / static_cast<double>(block);
        const double l = z > 1e-12 ? (-0.691 + 10.0 * std::log10(z)) : -120.0;
        if (l > -70.0) {
            z_blocks.push_back(z);
            l_blocks.push_back(l);
        }
    }
    if (z_blocks.empty()) {
        return -70.0;
    }

    double sum_abs = 0.0;
    for (double z : z_blocks) {
        sum_abs += z;
    }
    const double gamma_r = -0.691 + 10.0 * std::log10(sum_abs / static_cast<double>(z_blocks.size())) - 10.0;

    double sum_rel = 0.0;
    std::size_t count_rel = 0;
    for (std::size_t i = 0; i < z_blocks.size(); ++i) {
        if (l_blocks[i] > gamma_r) {
            sum_rel += z_blocks[i];
            ++count_rel;
        }
    }
    if (count_rel == 0) {
        return -70.0;
    }
    return -0.691 + 10.0 * std::log10(sum_rel / static_cast<double>(count_rel));
}

double TruePeakDb(const std::vector<float>& samples) {
    if (samples.empty()) {
        return -120.0;
    }
    const auto& phases = TruePeakPolyphase();
    const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(samples.size());
    constexpr int kTaps = 12;
    constexpr int kHalf = kTaps / 2;

    double peak = 0.0;
    for (std::ptrdiff_t i = 0; i < n; ++i) {
        peak = std::max(peak, static_cast<double>(std::abs(samples[static_cast<std::size_t>(i)])));
        for (int p = 0; p < 4; ++p) {
            double acc = 0.0;
            for (int k = 0; k < kTaps; ++k) {
                const std::ptrdiff_t idx = i + k - kHalf;
                if (idx >= 0 && idx < n) {
                    acc += static_cast<double>(samples[static_cast<std::size_t>(idx)]) * phases[p][k];
                }
            }
            peak = std::max(peak, std::abs(acc));
        }
    }
    return 20.0 * std::log10(std::max(peak, 1e-9));
}

std::vector<std::uint8_t> EncodeMp3(const std::vector<float>& samples, int sample_rate,
                                    int bitrate_kbps, int quality) {
    if (sample_rate <= 0) {
        throw std::runtime_error("EncodeMp3: sample_rate must be positive");
    }
    lame_global_flags* gfp = lame_init();
    if (gfp == nullptr) {
        throw std::runtime_error("EncodeMp3: lame_init failed");
    }
    lame_set_num_channels(gfp, 1);
    lame_set_mode(gfp, MONO);
    lame_set_in_samplerate(gfp, sample_rate);
    lame_set_out_samplerate(gfp, sample_rate);
    lame_set_brate(gfp, bitrate_kbps);
    lame_set_quality(gfp, quality);
    lame_set_bWriteVbrTag(gfp, 0);
    if (lame_init_params(gfp) < 0) {
        lame_close(gfp);
        throw std::runtime_error("EncodeMp3: lame_init_params failed");
    }

    std::vector<short> pcm(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const float clamped = std::clamp(samples[i], -1.0f, 1.0f);
        pcm[i] = static_cast<short>(std::lround(clamped * 32767.0f));
    }

    // LAME recommends 1.25 * num_samples + 7200 bytes.
    std::vector<std::uint8_t> out(static_cast<std::size_t>(1.25 * static_cast<double>(samples.size())) + 8192);
    std::size_t written = 0;
    if (!pcm.empty()) {
        const int encoded = lame_encode_buffer(gfp, pcm.data(), nullptr, static_cast<int>(pcm.size()),
                                               out.data(), static_cast<int>(out.size()));
        if (encoded < 0) {
            lame_close(gfp);
            throw std::runtime_error("EncodeMp3: lame_encode_buffer failed (" + std::to_string(encoded) + ")");
        }
        written += static_cast<std::size_t>(encoded);
    }
    const int flushed = lame_encode_flush(gfp, out.data() + written, static_cast<int>(out.size() - written));
    lame_close(gfp);
    if (flushed < 0) {
        throw std::runtime_error("EncodeMp3: lame_encode_flush failed (" + std::to_string(flushed) + ")");
    }
    written += static_cast<std::size_t>(flushed);
    out.resize(written);
    return out;
}

std::vector<float> DecodeMp3(const std::uint8_t* data, std::size_t size, int* sample_rate) {
    if (data == nullptr || size == 0) {
        if (sample_rate != nullptr) {
            *sample_rate = 0;
        }
        return {};
    }
    drmp3 mp3;
    if (!drmp3_init_memory(&mp3, data, size, nullptr)) {
        throw std::runtime_error("DecodeMp3: invalid MP3 data");
    }
    const drmp3_uint32 channels = mp3.channels;
    if (sample_rate != nullptr) {
        *sample_rate = static_cast<int>(mp3.sampleRate);
    }
    std::vector<float> mono;
    std::vector<float> chunk(4096 * std::max<drmp3_uint32>(1, channels));
    while (true) {
        const drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3, 4096, chunk.data());
        if (got == 0) {
            break;
        }
        if (channels <= 1) {
            mono.insert(mono.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
        } else {
            const float inv = 1.0f / static_cast<float>(channels);
            for (drmp3_uint64 f = 0; f < got; ++f) {
                float sum = 0.0f;
                for (drmp3_uint32 c = 0; c < channels; ++c) {
                    sum += chunk[f * channels + c];
                }
                mono.push_back(sum * inv);
            }
        }
    }
    drmp3_uninit(&mp3);
    return mono;
}

MasteredClip MasterClip(const Speech& speech, const MasterOptions& options) {
    Speech working = speech;
    TightenPauses(&working, options.max_pause_seconds, options.pause_level_db);
    TrimEdgeSilence(&working, options.edge_silence_seconds, options.edge_level_db);

    MasteredClip result;
    result.sample_rate = working.sample_rate;
    result.words = working.words;
    result.skips = working.skips;
    result.vtt = ToWebVtt(working);
    result.identity = working.identity;

    if (working.samples.empty()) {
        return result;
    }

    double ceiling_db = options.max_true_peak_db - 1.0;
    std::vector<std::uint8_t> mp3_bytes;
    std::vector<float> decoded;
    int decoded_rate = working.sample_rate;
    double peak_db = -120.0;

    for (int attempt = 0; attempt < 5; ++attempt) {
        std::vector<float> shaped = working.samples;
        const double ceiling_lin = std::pow(10.0, ceiling_db / 20.0);
        for (int iter = 0; iter < 3; ++iter) {
            const double current_lufs = IntegratedLoudnessLufs(shaped, working.sample_rate);
            if (current_lufs > -69.5) {
                const double gain = std::pow(10.0, (options.target_lufs - current_lufs) / 20.0);
                for (float& s : shaped) {
                    s = static_cast<float>(static_cast<double>(s) * gain);
                }
            }
            shaped = LookaheadLimit(shaped, working.sample_rate, ceiling_lin, options.limiter_lookahead_seconds);
        }
        mp3_bytes = EncodeMp3(shaped, working.sample_rate, options.mp3_bitrate_kbps, options.mp3_quality);
        decoded = DecodeMp3(mp3_bytes.data(), mp3_bytes.size(), &decoded_rate);
        peak_db = TruePeakDb(decoded);
        if (peak_db <= options.max_true_peak_db) {
            break;
        }
        ceiling_db -= (peak_db - options.max_true_peak_db) + 0.2;
    }

    result.mp3 = std::move(mp3_bytes);
    result.decoded_samples = std::move(decoded);
    result.sample_rate = decoded_rate > 0 ? decoded_rate : working.sample_rate;
    result.lufs = IntegratedLoudnessLufs(result.decoded_samples, result.sample_rate);
    result.true_peak_db = peak_db;
    result.seconds = result.sample_rate > 0
                         ? static_cast<double>(result.decoded_samples.size()) / static_cast<double>(result.sample_rate)
                         : 0.0;
    return result;
}

}  // namespace tts
