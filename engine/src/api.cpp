// SPDX-License-Identifier: GPL-3.0-or-later
// C API (MacMeeterEngine.h) on top of EngineCore + Backend.
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

#include "MacMeeterEngine.h"
#include "backend.hpp"
#include "engine_core.hpp"

struct mm_engine {
    mm::EngineCore core;
    std::unique_ptr<mm::Backend> backend = mm::makeBackend();
    mm::Routing routing;
    mm::BackendStatus status;
    std::string error;
};

namespace {

void copyString(char* dst, const std::string& src) {
    const size_t n = std::min(src.size(), size_t(MM_STR_LEN - 1));
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

bool validStrip(int s) { return s >= 0 && s < MM_NUM_STRIPS; }
bool validBus(int b) { return b >= 0 && b < MM_NUM_BUSES; }

}  // namespace

extern "C" {

int mm_list_devices(mm_device_info* out, int max_count) { return mm::listDevices(out, max_count); }
bool mm_drivers_installed(void) { return mm::driversInstalled(); }
void mm_set_device_change_callback(mm_device_change_fn fn, void* context) { mm::setDeviceChangeCallback(fn, context); }

mm_engine* mm_engine_create(void) { return new mm_engine(); }

void mm_engine_destroy(mm_engine* e) {
    if (!e) return;
    mm_engine_stop(e);
    delete e;
}

void mm_engine_set_input_device(mm_engine* e, mm_strip strip, const char* uid) {
    if (!e || (strip != MM_STRIP_HW1 && strip != MM_STRIP_HW2)) return;
    e->routing.inputUid[size_t(strip)] = uid ? uid : "";
}

void mm_engine_set_output_device(mm_engine* e, mm_output output, const char* uid) {
    if (!e || (output != MM_OUT_A1 && output != MM_OUT_A2)) return;
    e->routing.outputUid[size_t(output)] = uid ? uid : "";
}

void mm_engine_set_buffer_frames(mm_engine* e, int frames) {
    if (!e) return;
    e->routing.bufferFrames = std::clamp(frames, 64, 2048);
}

int mm_engine_start(mm_engine* e) {
    if (!e) return -1;
    mm_engine_stop(e);
    e->error.clear();
    if (!e->backend->start(e->routing, e->core, e->status, e->error)) {
        e->status = mm::BackendStatus{};
        return -1;
    }
    return 0;
}

void mm_engine_stop(mm_engine* e) {
    if (!e) return;
    e->backend->stop();
    e->status.running = false;
}

bool mm_engine_needs_restart(const mm_engine* e) {
    return e && (!e->status.running || e->backend->needsRestart());
}

const char* mm_engine_last_error(const mm_engine* e) { return e ? e->error.c_str() : "no engine"; }

void mm_engine_get_status(const mm_engine* e, mm_engine_status* out) {
    if (!out) return;
    std::memset(out, 0, sizeof(*out));
    if (!e) return;
    out->running = e->status.running;
    out->sample_rate = e->status.sampleRate;
    out->buffer_frames = e->status.bufferFrames;
    copyString(out->clock_device, e->status.clockDevice);
    for (int i = 0; i < MM_NUM_STRIPS; ++i) out->strip_connected[i] = e->status.stripConnected[size_t(i)];
    for (int i = 0; i < MM_NUM_OUTPUTS; ++i) out->output_connected[i] = e->status.outputConnected[size_t(i)];
    out->underruns = e->status.running ? e->core.underruns() : 0;
}

void mm_strip_set(mm_engine* e, mm_strip strip, mm_strip_param p, float v) {
    if (e && validStrip(strip)) e->core.mixer().setStrip(strip, p, v);
}
float mm_strip_get(const mm_engine* e, mm_strip strip, mm_strip_param p) {
    return (e && validStrip(strip)) ? e->core.mixer().strip(strip, p) : 0.0f;
}
void mm_bus_set(mm_engine* e, mm_bus bus, mm_bus_param p, float v) {
    if (e && validBus(bus)) e->core.mixer().setBus(bus, p, v);
}
float mm_bus_get(const mm_engine* e, mm_bus bus, mm_bus_param p) {
    return (e && validBus(bus)) ? e->core.mixer().bus(bus, p) : 0.0f;
}

void mm_strip_meter(mm_engine* e, mm_strip strip, float* l, float* r) {
    float a = 0, b = 0;
    if (e && validStrip(strip)) e->core.mixer().stripMeter(strip, a, b);
    if (l) *l = a;
    if (r) *r = b;
}
void mm_bus_meter(mm_engine* e, mm_bus bus, float* l, float* r) {
    float a = 0, b = 0;
    if (e && validBus(bus)) e->core.mixer().busMeter(bus, a, b);
    if (l) *l = a;
    if (r) *r = b;
}

}  // extern "C"
