// What is done to the engine's samples to make a voice or an effect: a tape's slowing, a pitch
// shift that keeps the formants, biquad filters, a compressor, a small room and a limiter. The
// filters and the compressor follow ffmpeg's (af_biquads, acompressor), so settings tried there
// carry over.
#include "internal.h"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <vector>

namespace tts::internal {
namespace {

constexpr double kPi = 3.14159265358979323846;

// ---- tape: read the samples at `rate` of their speed, with a windowed sinc between samples.
std::vector<float> Resample(const std::vector<float>& in, double rate) {
    constexpr int kHalf = 16;
    const double cutoff = std::min(1.0, 1.0 / rate) * 0.97;
    const std::size_t n = static_cast<std::size_t>(std::floor(static_cast<double>(in.size()) / rate));
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double at = static_cast<double>(i) * rate;
        const long center = static_cast<long>(std::floor(at));
        double sum = 0.0;
        double weights = 0.0;
        for (long k = center - kHalf + 1; k <= center + kHalf; ++k) {
            const double x = at - static_cast<double>(k);
            const double arg = kPi * x * cutoff;
            const double sinc = std::abs(arg) < 1e-12 ? 1.0 : std::sin(arg) / arg;
            const double w = 0.42 + 0.5 * std::cos(kPi * x / kHalf) + 0.08 * std::cos(2.0 * kPi * x / kHalf);
            const double weight = sinc * w;
            weights += weight;
            if (k >= 0 && k < static_cast<long>(in.size())) {
                sum += weight * in[static_cast<std::size_t>(k)];
            }
        }
        out[i] = static_cast<float>(weights != 0.0 ? sum / weights : 0.0);
    }
    return out;
}

// ---- pitch with formants kept: Rubber Band, offline, its finer engine.
void ShiftPitch(double ratio, int sample_rate, std::vector<float>* samples) {
    if (!(ratio > 0.0) || !std::isfinite(ratio)) {
        throw std::runtime_error("pitch ratio must be positive");
    }
    if (std::abs(ratio - 1.0) < 1e-9 || samples->empty()) {
        return;
    }
    using RB = RubberBand::RubberBandStretcher;
    RB stretcher(static_cast<std::size_t>(sample_rate), 1,
                 RB::OptionProcessOffline | RB::OptionEngineFiner | RB::OptionFormantPreserved |
                     RB::OptionPitchHighQuality,
                 1.0, ratio);
    const std::size_t n = samples->size();
    stretcher.setMaxProcessSize(n);
    const float* input = samples->data();
    stretcher.study(&input, n, true);
    stretcher.process(&input, n, true);
    std::vector<float> out;
    out.reserve(n);
    for (int available = stretcher.available(); available > 0; available = stretcher.available()) {
        std::vector<float> block(static_cast<std::size_t>(available));
        float* output = block.data();
        const std::size_t got = stretcher.retrieve(&output, block.size());
        out.insert(out.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(got));
    }
    out.resize(n, 0.0f);
    *samples = std::move(out);
}

// ---- biquads (Robert Bristow-Johnson's Audio EQ Cookbook), run as direct form I in double.
struct Biquad {
    double b0, b1, b2, a1, a2;
};

void Run(const Biquad& f, std::vector<float>* samples) {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (float& sample : *samples) {
        const double x = sample;
        const double y = f.b0 * x + f.b1 * x1 + f.b2 * x2 - f.a1 * y1 - f.a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        sample = static_cast<float>(y);
    }
}

Biquad Normalized(double b0, double b1, double b2, double a0, double a1, double a2) {
    return Biquad{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

Biquad MakeHighPass(double hz, int rate) {
    const double w = 2.0 * kPi * hz / rate;
    const double alpha = std::sin(w) / (2.0 * 0.707);
    const double c = std::cos(w);
    return Normalized((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha);
}

Biquad MakeShelf(double hz, double db, double q, int rate, bool low) {
    const double a = std::pow(10.0, db / 40.0);
    const double w = 2.0 * kPi * hz / rate;
    const double alpha = std::sin(w) / (2.0 * q);
    const double c = std::cos(w);
    const double s = 2.0 * std::sqrt(a) * alpha;
    if (low) {
        return Normalized(a * ((a + 1) - (a - 1) * c + s), 2 * a * ((a - 1) - (a + 1) * c),
                          a * ((a + 1) - (a - 1) * c - s), (a + 1) + (a - 1) * c + s,
                          -2 * ((a - 1) + (a + 1) * c), (a + 1) + (a - 1) * c - s);
    }
    return Normalized(a * ((a + 1) + (a - 1) * c + s), -2 * a * ((a - 1) + (a + 1) * c),
                      a * ((a + 1) + (a - 1) * c - s), (a + 1) - (a - 1) * c + s,
                      2 * ((a - 1) - (a + 1) * c), (a + 1) - (a - 1) * c - s);
}

Biquad MakePeak(double hz, double db, double q, int rate) {
    const double a = std::pow(10.0, db / 40.0);
    const double w = 2.0 * kPi * hz / rate;
    const double alpha = std::sin(w) / (2.0 * q);
    const double c = std::cos(w);
    return Normalized(1 + alpha * a, -2 * c, 1 - alpha * a, 1 + alpha / a, -2 * c, 1 - alpha / a);
}

// ---- compressor: ffmpeg's acompressor with RMS detection, a knee of 2.82843 and no makeup.
double Hermite(double x, double x0, double x1, double p0, double p1, double m0, double m1) {
    const double width = x1 - x0;
    const double t = (x - x0) / width;
    m0 *= width;
    m1 *= width;
    const double ct2 = -3 * p0 - 2 * m0 + 3 * p1 - m1;
    const double ct3 = 2 * p0 + m0 - 2 * p1 + m1;
    return ct3 * t * t * t + ct2 * t * t + m0 * t + p0;
}

void RunCompressor(const Compress& c, int rate, std::vector<float>* samples) {
    constexpr double kKnee = 2.82843;
    const double threshold = std::pow(10.0, c.threshold_db / 20.0);
    const double thres = std::log(threshold);
    const double knee_start = std::log(threshold / std::sqrt(kKnee));
    const double knee_stop = std::log(threshold * std::sqrt(kKnee));
    const double compressed_knee_stop = (knee_stop - thres) / c.ratio + thres;
    const double lin_knee_start = (threshold / std::sqrt(kKnee)) * (threshold / std::sqrt(kKnee));
    const double attack = std::min(1.0, 1.0 / (c.attack_ms * rate / 4000.0));
    const double release = std::min(1.0, 1.0 / (c.release_ms * rate / 4000.0));
    double level = 0.0;
    for (float& sample : *samples) {
        const double power = static_cast<double>(sample) * sample;
        level += (power - level) * (power > level ? attack : release);
        if (level > 0.0 && level > lin_knee_start) {
            const double slope = std::log(level) * 0.5;
            double gain = (slope - thres) / c.ratio + thres;
            if (slope < knee_stop) {
                gain = Hermite(slope, knee_start, knee_stop, knee_start, compressed_knee_stop, 1.0, 1.0 / c.ratio);
            }
            sample = static_cast<float>(sample * std::exp(gain - slope));
        }
    }
}

// ---- room: decaying noise as an impulse response, scaled to a sum of 1, mixed in.
std::vector<double> RoomResponse(int rate) {
    const std::size_t n = static_cast<std::size_t>(0.35 * rate);
    std::vector<double> noise(n);
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    const auto uniform = [&state] {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (static_cast<double>(state >> 11) + 0.5) / 9007199254740992.0;
    };
    for (std::size_t i = 0; i < n; ++i) {
        const double gauss = std::sqrt(-2.0 * std::log(uniform())) * std::cos(2.0 * kPi * uniform());
        noise[i] = gauss * std::exp(-static_cast<double>(i) / rate / 0.07);
    }
    std::vector<double> ir(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {  // a six-sample average dulls the top of the reflections
        double sum = 0.0;
        for (std::size_t k = 0; k < 6; ++k) {
            const long j = static_cast<long>(i) + static_cast<long>(k) - 3;
            if (j >= 0 && j < static_cast<long>(n)) {
                sum += noise[static_cast<std::size_t>(j)];
            }
        }
        ir[i] = sum / 6.0;
    }
    const std::size_t gap = static_cast<std::size_t>(0.004 * rate);  // the first reflection after 4 ms
    std::fill(ir.begin(), ir.begin() + static_cast<std::ptrdiff_t>(std::min(gap, n)), 0.0);
    double peak = 0.0;
    for (double v : ir) {
        peak = std::max(peak, std::abs(v));
    }
    for (double& v : ir) {
        v = peak > 0.0 ? v / (peak * 4.0) : 0.0;
    }
    ir[0] = 1.0;
    double total = 0.0;
    for (double v : ir) {
        total += std::abs(v);
    }
    for (double& v : ir) {
        v /= total;
    }
    return ir;
}

void AddRoom(double mix, int rate, std::vector<float>* samples) {
    const std::vector<double> ir = RoomResponse(rate);
    const std::vector<float> dry = *samples;
    for (std::size_t i = 0; i < dry.size(); ++i) {
        double wet = 0.0;
        const std::size_t taps = std::min(ir.size(), i + 1);
        for (std::size_t k = 0; k < taps; ++k) {
            wet += ir[k] * dry[i - k];
        }
        (*samples)[i] = static_cast<float>(dry[i] + mix * wet);
    }
}

// ---- limiter: the gain each sample needs, its minimum over the next 5 ms, back up over 50 ms.
void RunLimiter(double ceiling, int rate, std::vector<float>* samples) {
    const std::size_t n = samples->size();
    const std::size_t ahead = static_cast<std::size_t>(0.005 * rate);
    std::vector<double> need(n, 1.0);
    for (std::size_t i = 0; i < n; ++i) {
        const double v = std::abs((*samples)[i]);
        need[i] = v > ceiling ? ceiling / v : 1.0;
    }
    std::deque<std::size_t> window;  // indexes of a rising minimum over [i, i + ahead]
    std::vector<double> lowest(n, 1.0);
    for (std::size_t j = 0; j < n + ahead; ++j) {
        if (j < n) {
            while (!window.empty() && need[window.back()] >= need[j]) {
                window.pop_back();
            }
            window.push_back(j);
        }
        if (j >= ahead) {
            const std::size_t i = j - ahead;
            while (!window.empty() && window.front() < i) {
                window.pop_front();
            }
            lowest[i] = window.empty() ? 1.0 : need[window.front()];
        }
    }
    const double back = 1.0 - std::exp(-1.0 / (0.05 * rate));
    double gain = 1.0;
    for (std::size_t i = 0; i < n; ++i) {
        gain = lowest[i] < gain ? lowest[i] : gain + (1.0 - gain) * back;
        gain = std::min(gain, lowest[i]);
        (*samples)[i] = static_cast<float>((*samples)[i] * gain);
    }
}

}  // namespace

double PaceOf(const std::vector<Step>& steps) {
    double pace = 1.0;
    for (const Step& step : steps) {
        if (const Tape* tape = std::get_if<Tape>(&step)) {
            pace /= tape->rate;
        }
    }
    return pace;
}

double ApplySteps(const std::vector<Step>& steps, int sample_rate, std::vector<float>* samples) {
    double times = 1.0;
    for (const Step& step : steps) {
        if (const Tape* tape = std::get_if<Tape>(&step)) {
            if (!(tape->rate > 0.0)) {
                throw std::runtime_error("tape rate must be positive");
            }
            *samples = Resample(*samples, tape->rate);
            times /= tape->rate;
        } else if (const Pitch* pitch = std::get_if<Pitch>(&step)) {
            ShiftPitch(pitch->ratio, sample_rate, samples);
        } else if (const HighPass* high = std::get_if<HighPass>(&step)) {
            Run(MakeHighPass(high->hz, sample_rate), samples);
        } else if (const LowShelf* low = std::get_if<LowShelf>(&step)) {
            Run(MakeShelf(low->hz, low->db, low->q, sample_rate, true), samples);
        } else if (const HighShelf* top = std::get_if<HighShelf>(&step)) {
            Run(MakeShelf(top->hz, top->db, top->q, sample_rate, false), samples);
        } else if (const Peak* peak = std::get_if<Peak>(&step)) {
            Run(MakePeak(peak->hz, peak->db, peak->q, sample_rate), samples);
        } else if (const Compress* compress = std::get_if<Compress>(&step)) {
            RunCompressor(*compress, sample_rate, samples);
        } else if (const Room* room = std::get_if<Room>(&step)) {
            AddRoom(room->mix, sample_rate, samples);
        } else if (const Gain* gain = std::get_if<Gain>(&step)) {
            for (float& sample : *samples) {
                sample = static_cast<float>(sample * gain->factor);
            }
        } else if (const Limit* limit = std::get_if<Limit>(&step)) {
            RunLimiter(limit->ceiling, sample_rate, samples);
        }
    }
    return times;
}

}  // namespace tts::internal
