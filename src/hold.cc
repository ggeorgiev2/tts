// A word held longer, and a span made quieter: changes to the sound the engine made, after it
// made it. See Hold in tts.h.
#include "internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <stdexcept>
#include <vector>

namespace tts::internal {
namespace {

// The voice's period at `at`, in samples: the lag of the strongest self-likeness of 40 ms of
// sound, between 65 and 380 Hz.
int PeriodAt(const std::vector<float>& x, int sample_rate, std::size_t at) {
    const std::size_t frame = static_cast<std::size_t>(0.04 * sample_rate);
    const std::size_t end = std::min(x.size(), at + frame);
    std::vector<double> f(x.begin() + static_cast<long>(at), x.begin() + static_cast<long>(end));
    if (f.empty()) {
        return sample_rate / 150;
    }
    double mean = 0.0;
    for (double v : f) {
        mean += v;
    }
    mean /= static_cast<double>(f.size());
    double energy = 0.0;
    for (double& v : f) {
        v -= mean;
        energy += v * v;
    }
    energy = energy > 0.0 ? energy : 1.0;
    double best_c = 0.0;
    int best_lag = sample_rate / 150;
    for (int lag = sample_rate / 380; lag < sample_rate / 65; ++lag) {
        double c = 0.0;
        for (std::size_t k = 0; k + static_cast<std::size_t>(lag) < f.size(); k += 2) {
            c += f[k] * f[k + static_cast<std::size_t>(lag)];
        }
        c /= energy / 2.0;
        if (c > best_c * 1.05) {
            best_c = c;
            best_lag = lag;
        }
    }
    return best_lag;
}

std::size_t PeakIn(const std::vector<float>& x, long from, long to) {
    from = std::max(0L, from);
    to = std::min(static_cast<long>(x.size()) - 1, to);
    long best = from;
    for (long i = from; i <= to; ++i) {
        if (x[static_cast<std::size_t>(i)] > x[static_cast<std::size_t>(best)]) {
            best = i;
        }
    }
    return static_cast<std::size_t>(best);
}

float At(const std::vector<float>& x, long i) {
    return i >= 0 && i < static_cast<long>(x.size()) ? x[static_cast<std::size_t>(i)] : 0.0f;
}

// Normal numbers from a generator whose sequence the C++ standard fixes, so the same hold gives
// the same samples everywhere (std::normal_distribution differs between libraries).
class Noise {
   public:
    explicit Noise(std::uint32_t seed) : engine_(seed) {}
    double Gauss(double sd) {
        const double u1 = (static_cast<double>(engine_()) + 1.0) / 4294967296.0;
        const double u2 = static_cast<double>(engine_()) / 4294967296.0;
        return sd * std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
    }

   private:
    std::mt19937 engine_;
};

}  // namespace

std::pair<std::size_t, std::size_t> SoundingSpan(const std::vector<float>& x, int sample_rate, double start,
                                                 double end) {
    const std::size_t win = static_cast<std::size_t>(0.005 * sample_rate);
    const std::size_t a = static_cast<std::size_t>(std::clamp(start, 0.0, 1e9) * sample_rate);
    const std::size_t b = std::min(x.size(), static_cast<std::size_t>(std::max(0.0, end) * sample_rate));
    std::vector<double> env;
    for (std::size_t i = a; i + win <= b; i += win) {
        double s = 0.0;
        for (std::size_t k = i; k < i + win; ++k) {
            s += static_cast<double>(x[k]) * x[k];
        }
        env.push_back(std::sqrt(s / static_cast<double>(win)));
    }
    const std::size_t n = env.size();
    if (n < 4) {
        throw std::runtime_error("hold: the word is too short to hold");
    }
    // The word's own peak: in the middle half of its time, never a neighbour's sound at its edges.
    const std::size_t m0 = n / 4;
    const std::size_t m1 = std::max(m0 + 1, 3 * n / 4);
    std::size_t peak = m0;
    for (std::size_t i = m0; i < m1; ++i) {
        if (env[i] > env[peak]) {
            peak = i;
        }
    }
    const double floor = 0.10 * env[peak];
    std::size_t lo = peak;
    while (lo > 0 && env[lo - 1] > floor) {
        --lo;
    }
    std::size_t hi = peak;
    while (hi + 1 < n && env[hi + 1] > floor) {
        ++hi;
    }
    return {a + lo * win, a + (hi + 1) * win};
}

HeldSound HoldSound(std::vector<float>* samples, int sample_rate, double word_start, double word_end,
                    double seconds, std::uint32_t seed, double max_factor) {
    std::vector<float>& x = *samples;
    const auto [a, b] = SoundingSpan(x, sample_rate, word_start - 0.03, word_end + 0.03);
    HeldSound held;
    held.own_seconds = static_cast<double>(b - a) / sample_rate;
    // Only the middle of the sound is drawn out: its first and last eighth (its onset and its
    // way into the next word) stay as they were.
    const long want = std::lround(seconds * sample_rate) - static_cast<long>(b - a);
    if (want <= 0) {  // already that long: nothing to do, however short or unvoiced the word is
        held.seconds = held.own_seconds;
        held.at_seconds = static_cast<double>(a) / sample_rate;
        return held;
    }
    const long margin = static_cast<long>(0.12 * static_cast<double>(b - a));
    const long lo = static_cast<long>(a) + margin;
    const long hi = static_cast<long>(b) - margin;
    int period = PeriodAt(x, sample_rate, static_cast<std::size_t>(lo));
    // Pitch marks: one peak per voice period, each found near where the last period says.
    std::vector<long> marks = {static_cast<long>(PeakIn(x, lo, lo + period - 1))};
    while (true) {
        const long t = marks.back();
        const long guess = t + period;
        const long next = static_cast<long>(PeakIn(x, guess - period / 6, guess + period / 6));
        if (next + period >= hi || next <= t) {
            break;
        }
        period = static_cast<int>(std::lround(0.6 * period + 0.4 * static_cast<double>(next - t)));
        marks.push_back(next);
    }
    // The first drawn period needs a whole source period before it: a word at the very start of the
    // clip starts its held part one period later.
    while (marks.size() > 1 && marks.front() < marks[1] - marks[0]) {
        marks.erase(marks.begin());
    }
    if (marks.size() < 3) {
        throw std::runtime_error("hold: the word has too few voice periods to hold");
    }
    std::vector<long> per;
    for (std::size_t i = 0; i + 1 < marks.size(); ++i) {
        per.push_back(marks[i + 1] - marks[i]);
    }
    per.push_back(period);
    const long src_len = marks.back() - marks.front();
    const double top = std::clamp(max_factor, 1.0, kMaxHoldFactor);
    const long most = std::lround((top - 1.0) * static_cast<double>(src_len));
    long extra = want;
    if (extra > most) {
        extra = most;
        held.clamped = true;
    }
    if (extra == 0) {
        held.seconds = held.own_seconds;
        held.factor = 1.0;
        held.at_seconds = static_cast<double>(marks.front()) / sample_rate;
        return held;
    }
    const long out_len = src_len + extra;
    const double factor = static_cast<double>(out_len) / static_cast<double>(src_len);
    const long pm = *std::max_element(per.begin(), per.end());
    std::vector<double> buf(static_cast<std::size_t>(out_len + 4 * pm), 0.0);
    Noise noise(seed);
    double pos = 0.0;
    double drift = 0.0;
    long last = per.front();
    constexpr double kFallSemitones = 0.3;  // the held sound sags a little and ends a little lower
    const long n = static_cast<long>(marks.size());
    while (pos < static_cast<double>(out_len)) {
        // Where this output period is in the source, and the two source periods it blends.
        const double s = static_cast<double>(marks.front()) + pos / factor;
        long i = n - 2;
        for (long k = 0; k + 1 < n; ++k) {
            if (static_cast<double>(marks[static_cast<std::size_t>(k + 1)]) > s) {
                i = k;
                break;
            }
        }
        const double span = static_cast<double>(std::max(1L, marks[static_cast<std::size_t>(i + 1)] -
                                                             marks[static_cast<std::size_t>(i)]));
        const double wb = std::clamp((s - static_cast<double>(marks[static_cast<std::size_t>(i)])) / span, 0.0, 1.0);
        const long length = std::lround(static_cast<double>(per[static_cast<std::size_t>(i)]) * (1.0 - wb) +
                                        static_cast<double>(per[static_cast<std::size_t>(i + 1)]) * wb);
        const long q0 = static_cast<long>(pos) + 2 * pm - length;
        const double amp = 1.0 + noise.Gauss(0.015);
        const long c0 = marks[static_cast<std::size_t>(i)];
        const long c1 = marks[static_cast<std::size_t>(i + 1)];
        for (long k = 0; k < 2 * length; ++k) {
            const double window = 0.5 * (1.0 - std::cos(std::numbers::pi * static_cast<double>(k) /
                                                        static_cast<double>(length)));
            const double grain = At(x, c0 - length + k) * (1.0 - wb) + At(x, c1 - length + k) * wb;
            const long q = q0 + k;
            if (q >= 0 && q < static_cast<long>(buf.size())) {
                buf[static_cast<std::size_t>(q)] += grain * window * amp;
            }
        }
        const double f = pos / static_cast<double>(out_len);
        drift = 0.96 * drift + noise.Gauss(0.0012);
        double bend = -kFallSemitones * std::sin(std::numbers::pi * std::min(1.0, f)) * 0.6 -
                      kFallSemitones * 0.4 * f;
        if (f > 0.93) {
            bend *= 1.0 - (f - 0.93) / 0.07;  // back to the voice's own pitch at the joint
        }
        if (f < 0.05) {
            bend *= f / 0.05;
        }
        last = length;
        pos += static_cast<double>(length) / (std::pow(2.0, bend / 12.0) * (1.0 + drift)) *
               (1.0 + noise.Gauss(0.002));
    }
    const long end = static_cast<long>(pos);
    const long l0 = per.front();
    const long ln = last;
    // The output: the source up to the first mark, fading out over one period while the first
    // drawn period fades in; the drawn periods; then the source again from the mark the last
    // drawn period reached, fading in over one period.
    long tail = marks.front() + static_cast<long>(static_cast<double>(end) / factor);
    tail = *std::min_element(marks.begin(), marks.end(),
                             [tail](long p, long q) { return std::labs(p - tail) < std::labs(q - tail); });
    std::vector<float> out(x.begin(), x.begin() + (marks.front() - l0));
    std::vector<double> body(buf.begin() + (2 * pm - l0), buf.begin() + std::min<long>(static_cast<long>(buf.size()), 2 * pm + end + ln));
    for (long k = 0; k < l0; ++k) {
        body[static_cast<std::size_t>(k)] +=
            At(x, marks.front() - l0 + k) * 0.5 * (1.0 + std::cos(std::numbers::pi * static_cast<double>(k) / static_cast<double>(l0)));
    }
    const long bl = static_cast<long>(body.size());
    for (long k = 0; k < ln && k < bl; ++k) {
        body[static_cast<std::size_t>(bl - ln + k)] +=
            At(x, tail + k) * 0.5 * (1.0 - std::cos(std::numbers::pi * static_cast<double>(k) / static_cast<double>(ln)));
    }
    for (double v : body) {
        out.push_back(static_cast<float>(std::clamp(v, -1.0, 1.0)));
    }
    if (tail + ln < static_cast<long>(x.size())) {
        out.insert(out.end(), x.begin() + (tail + ln), x.end());
    }
    const long inserted = static_cast<long>(out.size()) - static_cast<long>(x.size());
    x = std::move(out);
    held.at_seconds = static_cast<double>(marks.front()) / sample_rate;
    held.added_seconds = static_cast<double>(inserted) / sample_rate;
    held.seconds = held.own_seconds + held.added_seconds;
    held.factor = factor;
    return held;
}

void ChangeLevel(std::vector<float>* samples, int sample_rate, double start, double end, double from, double to) {
    std::vector<float>& x = *samples;
    const long g0 = std::lround(start * sample_rate);
    const long g1 = std::max(g0 + 1, std::lround(end * sample_rate));
    const long ramp = std::lround(0.06 * sample_rate);  // eased in and out, no step in loudness
    for (long k = std::max(0L, g0 - ramp); k < std::min(static_cast<long>(x.size()), g1 + ramp); ++k) {
        const double edge = k < g0   ? static_cast<double>(k - (g0 - ramp)) / static_cast<double>(ramp)
                            : k > g1 ? static_cast<double>((g1 + ramp) - k) / static_cast<double>(ramp)
                                     : 1.0;
        const double through = std::clamp(static_cast<double>(k - g0) / static_cast<double>(g1 - g0), 0.0, 1.0);
        const double gain = from + (to - from) * through;
        x[static_cast<std::size_t>(k)] = static_cast<float>(x[static_cast<std::size_t>(k)] * (1.0 - (1.0 - gain) * edge));
    }
}

}  // namespace tts::internal
