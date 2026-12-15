// SPDX-License-Identifier: GPL-3.0-or-later
// Platform audio backend. backend_coreaudio.cpp implements it on macOS; elsewhere a
// stub reports that no audio system is available (used by the Linux tests).
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "MacMeeterEngine.h"
#include "engine_core.hpp"

namespace mm {

struct Routing {
    // Only HW1/HW2 and A1/A2 are read; the virtual strip and B1 are fixed.
    std::array<std::string, MM_NUM_STRIPS> inputUid;
    std::array<std::string, MM_NUM_OUTPUTS> outputUid;
    int bufferFrames = 512;
};

struct BackendStatus {
    bool running = false;
    double sampleRate = 0;
    int bufferFrames = 0;
    std::string clockDevice;
    std::array<bool, MM_NUM_STRIPS> stripConnected{};
    std::array<bool, MM_NUM_OUTPUTS> outputConnected{};
};

// Every role start() resolves, strips then outputs: HW1, HW2, virtual input, A1, A2, B1.
constexpr int kNumRoles = MM_NUM_STRIPS + MM_NUM_OUTPUTS;
using RoleUids = std::array<std::string, kNumRoles>;
using RoleDevices = std::array<uint32_t, kNumRoles>;  // device ID per role, 0 = absent
                                                      // (CoreAudio's kAudioObjectUnknown)

// Since start(): a device in use died or changed rate, or the audio service restarted
// (`inUseChanged`), or a role's device came, went or was replaced by a new object with
// the same UID. Unrelated devices (AirPlay, Continuity mics, other apps' aggregates)
// never count.
template <typename DeviceFor>
bool needsRestart(bool inUseChanged, const RoleUids& uids, const RoleDevices& atStart, DeviceFor&& deviceFor) {
    if (inUseChanged) return true;
    for (size_t r = 0; r < uids.size(); ++r)
        if (!uids[r].empty() && deviceFor(uids[r]) != atStart[r]) return true;
    return false;
}

class Backend {
public:
    virtual ~Backend() = default;
    // Opens the devices, configures `core`, starts IO. On failure everything is
    // closed again and `error` says why.
    virtual bool start(const Routing& routing, EngineCore& core, BackendStatus& status, std::string& error) = 0;
    virtual void stop() = 0;
    // See mm::needsRestart above. Main thread only.
    virtual bool needsRestart() const = 0;
};

std::unique_ptr<Backend> makeBackend();
int listDevices(mm_device_info* out, int maxCount);
bool driversInstalled();
void setDeviceChangeCallback(mm_device_change_fn fn, void* context);

}  // namespace mm
