// SPDX-License-Identifier: GPL-3.0-or-later
// Platform audio backend. backend_coreaudio.cpp implements it on macOS; elsewhere a
// stub reports that no audio system is available (used by the Linux tests).
#pragma once

#include <array>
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

class Backend {
public:
    virtual ~Backend() = default;
    // Opens the devices, configures `core`, starts IO. On failure everything is
    // closed again and `error` says why.
    virtual bool start(const Routing& routing, EngineCore& core, BackendStatus& status, std::string& error) = 0;
    virtual void stop() = 0;
};

std::unique_ptr<Backend> makeBackend();
int listDevices(mm_device_info* out, int maxCount);
bool driversInstalled();
void setDeviceChangeCallback(mm_device_change_fn fn, void* context);

}  // namespace mm
