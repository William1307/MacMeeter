// SPDX-License-Identifier: GPL-3.0-or-later
// Connects device threads to the mixer. Platform independent, so it can be driven
// by CoreAudio on macOS and by a simulated clock in the tests.
//
//   input device thread  --pushInput()-->  ring --DriftReader--> +
//                                                                  mixer (master thread)
//   master device thread --renderMaster()-------------------------/   |
//                                                                      v
//   output device thread <--pullOutput()-- DriftReader -- ring <-- bus A / bus B
//
// The master (clock) device calls renderMaster() once per IO cycle. Ports that live
// on the master device itself skip the ring ("direct"): their audio is handed to
// renderMaster() and read back from bus() in the same callback.
#pragma once

#include <array>
#include <cmath>
#include <vector>

#include "MacMeeterEngine.h"
#include "drift_reader.hpp"
#include "mixer.hpp"
#include "ring_buffer.hpp"

namespace mm {

struct PortConfig {
    bool enabled = false;
    bool direct = false;        // lives on the master device: no ring, no resampling
    double deviceRate = 48000;  // nominal rate of the device on the other side
    int deviceBuffer = 512;     // that device's IO buffer size in frames
};

class EngineCore {
public:
    Mixer& mixer() { return mixer_; }
    const Mixer& mixer() const { return mixer_; }

    // Not real-time safe. Call only while no device thread runs.
    void configure(double engineRate, int masterBuffer,
                   const std::array<PortConfig, MM_NUM_STRIPS>& inputs,
                   const std::array<PortConfig, MM_NUM_OUTPUTS>& outputs);

    // hostSeconds: host time of the calling device's IO callback. A ring starts only once
    // the devices on both of its sides run at their nominal rate (RateWatch). NaN: unknown.

    // Input device thread (non-direct strips only). Stereo, device rate.
    void pushInput(int strip, const float* stereo, int frames, double hostSeconds = NAN);

    // Master device thread. direct[s] is stereo input for strips on the master
    // device (null otherwise). Afterwards bus(MM_BUS_A / MM_BUS_B) holds this cycle's mix.
    void renderMaster(int frames, const float* const direct[MM_NUM_STRIPS], double hostSeconds = NAN);
    const float* bus(int b) const { return busBuf_[size_t(b)].data(); }

    // Output device thread (non-direct outputs only). Stereo, device rate.
    void pullOutput(int output, float* stereo, int frames, double hostSeconds = NAN);

    static int busForOutput(int output) { return output == MM_OUT_B1 ? MM_BUS_B : MM_BUS_A; }
    unsigned underruns() const;
    int maxFrames() const { return maxFrames_; }

private:
    struct Port {
        PortConfig cfg;
        StereoRing ring;
        DriftReader reader;
        RateWatch watch;  // the device on the other side of the ring from the master
    };

    Mixer mixer_;
    std::array<Port, MM_NUM_STRIPS> in_;
    std::array<Port, MM_NUM_OUTPUTS> out_;
    std::array<std::vector<float>, MM_NUM_STRIPS> stripBuf_;
    std::array<std::vector<float>, MM_NUM_BUSES> busBuf_;
    int maxFrames_ = 0;
    RateWatch masterWatch_;
};

}  // namespace mm
