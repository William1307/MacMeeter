// SPDX-License-Identifier: GPL-3.0-or-later
// The mixing desk: 3 input strips -> 2 buses (A, B). Platform independent.
#pragma once

#include <array>
#include <atomic>

#include "MacMeeterEngine.h"
#include "dsp.hpp"

namespace mm {

class Mixer {
public:
    Mixer();

    // Not real-time safe. Call while no audio thread is running.
    void prepare(double sampleRate, int maxFrames);

    // Real-time safe. `strips[i]` is interleaved stereo input for strip i, or null for
    // silence; it is processed in place. busA / busB receive interleaved stereo.
    void process(float* const strips[MM_NUM_STRIPS], int frames, float* busA, float* busB);

    // Any thread.
    void setStrip(int strip, int param, float value);
    float strip(int strip, int param) const;
    void setBus(int bus, int param, float value);
    float bus(int bus, int param) const;
    void stripMeter(int strip, float& l, float& r) { strips_[size_t(strip)].meter.take(l, r); }
    void busMeter(int bus, float& l, float& r) { buses_[size_t(bus)].meter.take(l, r); }

    static float clampStripParam(int param, float value);
    static float clampBusParam(int param, float value);

private:
    struct Strip {
        std::array<std::atomic<float>, MM_STRIP_PARAM_COUNT> p;
        ThreeBandEq eq;
        Audibility audibility;
        SmoothedGain fader;
        float routeGain[MM_NUM_BUSES] = {1.0f, 1.0f};
        PeakMeter meter;
    };
    struct Bus {
        std::array<std::atomic<float>, MM_BUS_PARAM_COUNT> p;
        SmoothedGain fader;
        PeakMeter meter;
    };

    void processChunk(float* const strips[MM_NUM_STRIPS], int frames, float* busA, float* busB);

    std::array<Strip, MM_NUM_STRIPS> strips_;
    std::array<Bus, MM_NUM_BUSES> buses_;
    double sampleRate_ = 48000.0;
    int maxFrames_ = 0;
};

}  // namespace mm
