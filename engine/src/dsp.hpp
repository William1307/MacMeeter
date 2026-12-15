// SPDX-License-Identifier: GPL-3.0-or-later
// Small real-time safe DSP building blocks. Nothing here allocates or locks.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mm {

constexpr float kMinDb = -60.0f;   // fader bottom = silence
constexpr float kMaxDb = 12.0f;

inline float dbToGain(float db) {
    if (db <= kMinDb) return 0.0f;
    return std::pow(10.0f, db / 20.0f);
}

inline float gainToDb(float g) {
    if (g <= 1e-9f) return -180.0f;
    return 20.0f * std::log10(g);
}

// Lock-free "max" on an atomic float, used by the audio thread to publish peaks.
inline void atomicMax(std::atomic<float>& a, float v) {
    float cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
    }
}

// Stereo peak meter. Audio thread calls feed(); UI thread calls take().
struct PeakMeter {
    std::atomic<float> left{0.0f}, right{0.0f};

    void feed(const float* stereo, int frames) {
        float l = 0.0f, r = 0.0f;
        for (int i = 0; i < frames; ++i) {
            l = std::max(l, std::fabs(stereo[2 * i]));
            r = std::max(r, std::fabs(stereo[2 * i + 1]));
        }
        atomicMax(left, l);
        atomicMax(right, r);
    }
    void take(float& l, float& r) {
        l = left.exchange(0.0f, std::memory_order_relaxed);
        r = right.exchange(0.0f, std::memory_order_relaxed);
    }
};

// RBJ cookbook biquad, transposed direct form II, stereo.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1[2] = {0, 0}, z2[2] = {0, 0};

    enum class Type { LowShelf, Peak, HighShelf };

    void design(Type type, double sampleRate, double freq, double gainDb, double q) {
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * M_PI * freq / sampleRate;
        const double cw = std::cos(w0), sw = std::sin(w0);
        double nb0, nb1, nb2, na0, na1, na2;
        if (type == Type::Peak) {
            const double alpha = sw / (2.0 * q);
            nb0 = 1 + alpha * A; nb1 = -2 * cw; nb2 = 1 - alpha * A;
            na0 = 1 + alpha / A; na1 = -2 * cw; na2 = 1 - alpha / A;
        } else {
            // shelf slope S = 1
            const double alpha = sw / 2.0 * std::sqrt((A + 1 / A) * (1 / 1.0 - 1) + 2);
            const double sq = 2 * std::sqrt(A) * alpha;
            if (type == Type::LowShelf) {
                nb0 = A * ((A + 1) - (A - 1) * cw + sq);
                nb1 = 2 * A * ((A - 1) - (A + 1) * cw);
                nb2 = A * ((A + 1) - (A - 1) * cw - sq);
                na0 = (A + 1) + (A - 1) * cw + sq;
                na1 = -2 * ((A - 1) + (A + 1) * cw);
                na2 = (A + 1) + (A - 1) * cw - sq;
            } else {
                nb0 = A * ((A + 1) + (A - 1) * cw + sq);
                nb1 = -2 * A * ((A - 1) + (A + 1) * cw);
                nb2 = A * ((A + 1) + (A - 1) * cw - sq);
                na0 = (A + 1) - (A - 1) * cw + sq;
                na1 = 2 * ((A - 1) - (A + 1) * cw);
                na2 = (A + 1) - (A - 1) * cw - sq;
            }
        }
        b0 = float(nb0 / na0); b1 = float(nb1 / na0); b2 = float(nb2 / na0);
        a1 = float(na1 / na0); a2 = float(na2 / na0);
    }

    void reset() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }

    void process(float* stereo, int frames) {
        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                const float x = stereo[2 * i + c];
                const float y = b0 * x + z1[c];
                z1[c] = b1 * x - a1 * y + z2[c];
                z2[c] = b2 * x - a2 * y;
                stereo[2 * i + c] = y;
            }
        }
    }
};

// 3-band EQ: low shelf 120 Hz, peak 1.2 kHz, high shelf 7 kHz. Bypassed when flat.
class ThreeBandEq {
public:
    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        designed_ = false;
        for (auto& b : bands_) b.reset();
    }
    // Called on the audio thread with the current target gains.
    void process(float* stereo, int frames, float lowDb, float midDb, float highDb) {
        if (!designed_ || lowDb != low_ || midDb != mid_ || highDb != high_) {
            low_ = lowDb; mid_ = midDb; high_ = highDb;
            bands_[0].design(Biquad::Type::LowShelf, sampleRate_, 120.0, low_, 0.707);
            bands_[1].design(Biquad::Type::Peak, sampleRate_, 1200.0, mid_, 0.7);
            bands_[2].design(Biquad::Type::HighShelf, sampleRate_, 7000.0, high_, 0.707);
            designed_ = true;
        }
        if (low_ == 0.0f && mid_ == 0.0f && high_ == 0.0f) return;
        if (low_ != 0.0f) bands_[0].process(stereo, frames);
        if (mid_ != 0.0f) bands_[1].process(stereo, frames);
        if (high_ != 0.0f) bands_[2].process(stereo, frames);
    }

private:
    double sampleRate_ = 48000.0;
    bool designed_ = false;
    float low_ = 0, mid_ = 0, high_ = 0;
    Biquad bands_[3];
};

// One-knob voice processor ("Audibility", 0..10): gate + compressor + make-up.
// Curve is documented in docs/reference.md section 7.
class Audibility {
public:
    void prepare(double sampleRate) {
        sr_ = sampleRate;
        env_ = 0.0f;
        gateGain_ = 1.0f;
        compGain_ = 1.0f;
        attack_ = coef(0.005);   // 5 ms
        release_ = coef(0.120);  // 120 ms
        gateOpen_ = coef(0.002);
        gateClose_ = coef(0.150);
    }

    void process(float* stereo, int frames, float knob) {
        if (knob <= 0.0f) { gateGain_ = 1.0f; compGain_ = 1.0f; return; }
        knob = std::min(knob, 10.0f);
        const float threshDb = -3.0f * knob;
        const float ratio = 1.0f + 0.3f * knob;
        const float makeup = dbToGain(0.9f * knob);
        const float gateDb = -75.0f + 2.5f * knob;
        for (int i = 0; i < frames; ++i) {
            const float l = stereo[2 * i], r = stereo[2 * i + 1];
            const float x = std::max(std::fabs(l), std::fabs(r));
            const float c = x > env_ ? attack_ : release_;
            env_ = x + c * (env_ - x);
            const float envDb = gainToDb(env_);

            const float gateTarget = envDb < gateDb ? 0.0f : 1.0f;
            const float gc = gateTarget > gateGain_ ? gateOpen_ : gateClose_;
            gateGain_ = gateTarget + gc * (gateGain_ - gateTarget);

            // Gain reduction follows the smoothed envelope, so it is smooth too.
            compGain_ = 1.0f;
            if (envDb > threshDb) {
                const float outDb = threshDb + (envDb - threshDb) / ratio;
                compGain_ = std::pow(10.0f, (outDb - envDb) / 20.0f);
            }

            const float g = gateGain_ * compGain_ * makeup;
            stereo[2 * i] = l * g;
            stereo[2 * i + 1] = r * g;
        }
    }

private:
    float coef(double seconds) const { return float(std::exp(-1.0 / (seconds * sr_))); }
    double sr_ = 48000.0;
    float env_ = 0, gateGain_ = 1, compGain_ = 1;
    float attack_ = 0, release_ = 0, gateOpen_ = 0, gateClose_ = 0;
};

// Applies a gain that ramps linearly from the previous block's value to the new one,
// so fader moves do not click.
class SmoothedGain {
public:
    void reset(float g) { current_ = g; }
    void apply(float* stereo, int frames, float target) {
        if (frames <= 0) return;
        if (current_ == target) {
            if (target == 1.0f) return;
            for (int i = 0; i < 2 * frames; ++i) stereo[i] *= target;
            return;
        }
        const float step = (target - current_) / float(frames);
        float g = current_;
        for (int i = 0; i < frames; ++i) {
            g += step;
            stereo[2 * i] *= g;
            stereo[2 * i + 1] *= g;
        }
        current_ = target;
    }
    float current() const { return current_; }

private:
    float current_ = 1.0f;
};

}  // namespace mm
