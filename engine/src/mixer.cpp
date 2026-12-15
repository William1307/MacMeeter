// SPDX-License-Identifier: GPL-3.0-or-later
#include "mixer.hpp"

#include <algorithm>
#include <cstring>

namespace mm {

namespace {

// Adds src * gain to dst, ramping the gain from g0 to g1 across the block.
void addRamped(float* dst, const float* src, int frames, float g0, float g1) {
    if (g0 == 0.0f && g1 == 0.0f) return;
    if (g0 == g1) {
        for (int i = 0; i < 2 * frames; ++i) dst[i] += src[i] * g1;
        return;
    }
    const float step = (g1 - g0) / float(frames);
    float g = g0;
    for (int i = 0; i < frames; ++i) {
        g += step;
        dst[2 * i] += src[2 * i] * g;
        dst[2 * i + 1] += src[2 * i + 1] * g;
    }
}

void toMono(float* stereo, int frames) {
    for (int i = 0; i < frames; ++i) {
        const float m = 0.5f * (stereo[2 * i] + stereo[2 * i + 1]);
        stereo[2 * i] = m;
        stereo[2 * i + 1] = m;
    }
}

// Balance control: -0.5 = left only, +0.5 = right only, 0 = unchanged.
void applyBalance(float* stereo, int frames, float pan) {
    if (pan == 0.0f) return;
    const float gl = std::clamp(1.0f - 2.0f * pan, 0.0f, 1.0f);
    const float gr = std::clamp(1.0f + 2.0f * pan, 0.0f, 1.0f);
    for (int i = 0; i < frames; ++i) {
        stereo[2 * i] *= gl;
        stereo[2 * i + 1] *= gr;
    }
}

bool on(float v) { return v >= 0.5f; }

}  // namespace

Mixer::Mixer() {
    for (auto& s : strips_) {
        for (auto& v : s.p) v.store(0.0f);
        s.p[MM_STRIP_ROUTE_A].store(1.0f);
        s.p[MM_STRIP_ROUTE_B].store(1.0f);
    }
    for (auto& b : buses_) {
        for (auto& v : b.p) v.store(0.0f);
    }
}

float Mixer::clampStripParam(int param, float v) {
    switch (param) {
        case MM_STRIP_GAIN_DB: return std::clamp(v, kMinDb, kMaxDb);
        case MM_STRIP_PAN: return std::clamp(v, -0.5f, 0.5f);
        case MM_STRIP_TONE: return std::clamp(v, -1.0f, 1.0f);
        case MM_STRIP_EQ_LOW_DB:
        case MM_STRIP_EQ_MID_DB:
        case MM_STRIP_EQ_HIGH_DB: return std::clamp(v, -12.0f, 12.0f);
        case MM_STRIP_AUDIBILITY: return std::clamp(v, 0.0f, 10.0f);
        default: return on(v) ? 1.0f : 0.0f;
    }
}

float Mixer::clampBusParam(int param, float v) {
    if (param == MM_BUS_GAIN_DB) return std::clamp(v, kMinDb, kMaxDb);
    return on(v) ? 1.0f : 0.0f;
}

void Mixer::setStrip(int strip, int param, float value) {
    if (strip < 0 || strip >= MM_NUM_STRIPS || param < 0 || param >= MM_STRIP_PARAM_COUNT) return;
    strips_[size_t(strip)].p[size_t(param)].store(clampStripParam(param, value), std::memory_order_relaxed);
}

float Mixer::strip(int strip, int param) const {
    if (strip < 0 || strip >= MM_NUM_STRIPS || param < 0 || param >= MM_STRIP_PARAM_COUNT) return 0.0f;
    return strips_[size_t(strip)].p[size_t(param)].load(std::memory_order_relaxed);
}

void Mixer::setBus(int bus, int param, float value) {
    if (bus < 0 || bus >= MM_NUM_BUSES || param < 0 || param >= MM_BUS_PARAM_COUNT) return;
    buses_[size_t(bus)].p[size_t(param)].store(clampBusParam(param, value), std::memory_order_relaxed);
}

float Mixer::bus(int bus, int param) const {
    if (bus < 0 || bus >= MM_NUM_BUSES || param < 0 || param >= MM_BUS_PARAM_COUNT) return 0.0f;
    return buses_[size_t(bus)].p[size_t(param)].load(std::memory_order_relaxed);
}

void Mixer::prepare(double sampleRate, int maxFrames) {
    sampleRate_ = sampleRate;
    maxFrames_ = std::max(maxFrames, 16);
    for (auto& s : strips_) {
        s.eq.prepare(sampleRate);
        s.audibility.prepare(sampleRate);
        s.fader.reset(dbToGain(s.p[MM_STRIP_GAIN_DB].load()));
        s.routeGain[0] = s.routeGain[1] = 0.0f;  // fade in on start
    }
    for (auto& b : buses_) {
        b.fader.reset(on(b.p[MM_BUS_MUTE].load()) ? 0.0f : dbToGain(b.p[MM_BUS_GAIN_DB].load()));
    }
}

void Mixer::process(float* const strips[MM_NUM_STRIPS], int frames, float* busA, float* busB) {
    int done = 0;
    while (done < frames) {
        const int n = std::min(frames - done, maxFrames_);
        float* chunk[MM_NUM_STRIPS];
        for (int s = 0; s < MM_NUM_STRIPS; ++s) chunk[s] = strips[s] ? strips[s] + 2 * done : nullptr;
        processChunk(chunk, n, busA + 2 * done, busB + 2 * done);
        done += n;
    }
}

void Mixer::processChunk(float* const in[MM_NUM_STRIPS], int frames, float* busA, float* busB) {
    std::memset(busA, 0, sizeof(float) * 2 * size_t(frames));
    std::memset(busB, 0, sizeof(float) * 2 * size_t(frames));
    float* bus[MM_NUM_BUSES] = {busA, busB};

    bool anySolo = false;
    for (auto& s : strips_) anySolo |= on(s.p[MM_STRIP_SOLO].load(std::memory_order_relaxed));

    for (int si = 0; si < MM_NUM_STRIPS; ++si) {
        Strip& s = strips_[size_t(si)];
        auto get = [&](int p) { return s.p[size_t(p)].load(std::memory_order_relaxed); };
        const bool audible = !on(get(MM_STRIP_MUTE)) && (!anySolo || on(get(MM_STRIP_SOLO)));
        const float targetRoute[MM_NUM_BUSES] = {
            audible && on(get(MM_STRIP_ROUTE_A)) ? 1.0f : 0.0f,
            audible && on(get(MM_STRIP_ROUTE_B)) ? 1.0f : 0.0f,
        };

        float* x = in[si];
        if (!x) {
            // No device: keep state moving so meters drop and ramps finish.
            s.fader.reset(dbToGain(get(MM_STRIP_GAIN_DB)));
            for (int b = 0; b < MM_NUM_BUSES; ++b) s.routeGain[b] = targetRoute[b];
            continue;
        }

        if (on(get(MM_STRIP_MONO))) toMono(x, frames);

        const float tone = get(MM_STRIP_TONE) * 6.0f;  // Intellipan colour: tilt EQ
        s.eq.process(x, frames,
                     std::clamp(get(MM_STRIP_EQ_LOW_DB) - tone, -18.0f, 18.0f),
                     get(MM_STRIP_EQ_MID_DB),
                     std::clamp(get(MM_STRIP_EQ_HIGH_DB) + tone, -18.0f, 18.0f));

        if (si != MM_STRIP_VIRTUAL) s.audibility.process(x, frames, get(MM_STRIP_AUDIBILITY));

        applyBalance(x, frames, get(MM_STRIP_PAN));
        s.fader.apply(x, frames, dbToGain(get(MM_STRIP_GAIN_DB)));
        s.meter.feed(x, frames);  // post-fader, pre-mute (you still see your mic while muted)

        for (int b = 0; b < MM_NUM_BUSES; ++b) {
            addRamped(bus[b], x, frames, s.routeGain[b], targetRoute[b]);
            s.routeGain[b] = targetRoute[b];
        }
    }

    for (int bi = 0; bi < MM_NUM_BUSES; ++bi) {
        Bus& b = buses_[size_t(bi)];
        float* y = bus[bi];
        const bool mute = on(b.p[MM_BUS_MUTE].load(std::memory_order_relaxed));
        const float g = mute ? 0.0f : dbToGain(b.p[MM_BUS_GAIN_DB].load(std::memory_order_relaxed));
        if (on(b.p[MM_BUS_MONO].load(std::memory_order_relaxed))) toMono(y, frames);
        b.fader.apply(y, frames, g);
        b.meter.feed(y, frames);
    }
}

}  // namespace mm
