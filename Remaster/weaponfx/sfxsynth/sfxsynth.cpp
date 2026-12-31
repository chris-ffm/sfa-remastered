#include "sfxsynth.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sfxsynth {
namespace {

struct Noise {
    uint32_t s;
    double operator()() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return double(s) / 2147483648.0 - 1; }
};

struct Filter {   // second order band pass, stable at every pitch
    double a = 0, c1 = 0, c2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Filter(const Band& b, int rate) { tune(b, b.hz, rate); }
    void tune(const Band& b, double hz, int rate) {
        a = c1 = c2 = 0;
        if (hz <= 0 || hz >= rate * 0.49) return;   // above half the sample rate: silent
        const double w = 2 * std::numbers::pi * hz / rate, k = std::sin(w) * b.width / 2;
        a = k / (1 + k); c1 = -2 * std::cos(w) / (1 + k); c2 = (1 - k) / (1 + k);
    }
    double operator()(double x) {
        const double y = a * (x - x2) - c1 * y1 - c2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
};

double ramp(double t, double from, double to) {   // soft transition 0 → 1; without a time span equal to 1
    if (to <= from) return 1;
    const double x = std::clamp((t - from) / (to - from), 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

struct Voice {
    const Layer& layer;
    std::vector<Filter> filters;
    std::vector<double> echo;   // ring buffer of the buzzing
    size_t pos = 0, count = 0;
    int rate;

    Voice(const Layer& l, int r) : layer(l), rate(r) {
        for (const Band& b : l.bands) filters.emplace_back(b, rate);
        if (l.echo_ms > 0 && l.echo_mix > 0) echo.resize(size_t(std::max(1.0, std::round(l.echo_ms * rate / 1000))));
    }
    double operator()(double t, double shared, Noise& noise) {
        double x = 0;
        if (layer.glide != 0 && count++ % 16 == 0)
            for (size_t b = 0; b < filters.size(); ++b) filters[b].tune(layer.bands[b], layer.bands[b].hz * std::exp2(layer.glide * std::max(0.0, t - layer.in_from)), rate);
        for (size_t b = 0; b < filters.size(); ++b) x += filters[b](layer.independent ? noise() : shared) * layer.bands[b].gain;
        if (!echo.empty()) {
            double& e = echo[pos];
            e = x + layer.echo_feedback * e;
            x = (1 - layer.echo_mix) * x + layer.echo_mix * e;
            pos = (pos + 1) % echo.size();
        }
        const double out = layer.out_to > layer.out_from ? 1 - ramp(t, layer.out_from, layer.out_to) : 1;
        return x * layer.gain * std::exp(-layer.decay * t) * (1 + layer.punch * std::exp(-layer.punch_decay * t)) * ramp(t, layer.in_from, layer.in_to) * out;
    }
};

} // namespace

std::vector<int16_t> render(const Sound& s, int rate) {
    if (rate < 1000 || rate > 384000 || !(s.seconds > 0) || s.seconds > 60) return {};
    Noise noise{s.seed ? s.seed : 1};
    std::vector<Voice> voices;
    for (const Layer& l : s.layers) voices.emplace_back(l, rate);
    const bool shared_used = std::any_of(s.layers.begin(), s.layers.end(), [](const Layer& l) { return !l.independent; });
    std::vector<double> sum(size_t(s.seconds * rate));
    double top = 1e-9;
    for (size_t i = 0; i < sum.size(); ++i) {
        const double t = double(i) / rate, shared = shared_used ? noise() : 0;
        for (Voice& v : voices) sum[i] += v(t, shared, noise);
        sum[i] *= ramp(t, 0, s.attack) * ramp(s.seconds - t, 0, s.release);
        top = std::max(top, std::abs(sum[i]));
    }
    std::vector<int16_t> out;
    out.reserve(sum.size());
    for (double x : sum) {
        x /= top;
        if (s.drive > 0) x = std::tanh(s.drive * x) / std::tanh(s.drive);
        out.push_back(int16_t(std::lround(x * std::clamp(s.level, 0.0, 32767.0))));
    }
    return out;
}

} // namespace sfxsynth
