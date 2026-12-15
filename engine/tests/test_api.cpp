// SPDX-License-Identifier: GPL-3.0-or-later
// C API tests that need no audio hardware.
#include <cstring>

#include <cstdint>
#include <map>
#include <string>

#include "MacMeeterEngine.h"
#include "backend.hpp"
#include "testing.hpp"

namespace {

TEST(api_defaults_and_clamping) {
    mm_engine* e = mm_engine_create();
    CHECK(mm_strip_get(e, MM_STRIP_HW1, MM_STRIP_GAIN_DB) == 0.0f);
    CHECK(mm_strip_get(e, MM_STRIP_HW1, MM_STRIP_ROUTE_A) == 1.0f);
    CHECK(mm_strip_get(e, MM_STRIP_VIRTUAL, MM_STRIP_ROUTE_B) == 1.0f);
    CHECK(mm_strip_get(e, MM_STRIP_HW2, MM_STRIP_MUTE) == 0.0f);

    mm_strip_set(e, MM_STRIP_HW1, MM_STRIP_GAIN_DB, -100.0f);
    CHECK(mm_strip_get(e, MM_STRIP_HW1, MM_STRIP_GAIN_DB) == -60.0f);
    mm_strip_set(e, MM_STRIP_HW1, MM_STRIP_PAN, 3.0f);
    CHECK(mm_strip_get(e, MM_STRIP_HW1, MM_STRIP_PAN) == 0.5f);
    mm_strip_set(e, MM_STRIP_VIRTUAL, MM_STRIP_EQ_LOW_DB, 40.0f);
    CHECK(mm_strip_get(e, MM_STRIP_VIRTUAL, MM_STRIP_EQ_LOW_DB) == 12.0f);
    mm_strip_set(e, MM_STRIP_HW2, MM_STRIP_AUDIBILITY, 11.0f);
    CHECK(mm_strip_get(e, MM_STRIP_HW2, MM_STRIP_AUDIBILITY) == 10.0f);
    mm_strip_set(e, MM_STRIP_HW2, MM_STRIP_SOLO, 0.7f);
    CHECK(mm_strip_get(e, MM_STRIP_HW2, MM_STRIP_SOLO) == 1.0f);
    mm_bus_set(e, MM_BUS_B, MM_BUS_GAIN_DB, 20.0f);
    CHECK(mm_bus_get(e, MM_BUS_B, MM_BUS_GAIN_DB) == 12.0f);

    // Out-of-range indices are ignored, not crashes.
    mm_strip_set(e, (mm_strip)7, MM_STRIP_GAIN_DB, 1.0f);
    CHECK(mm_strip_get(e, (mm_strip)7, MM_STRIP_GAIN_DB) == 0.0f);
    mm_strip_set(e, MM_STRIP_HW1, (mm_strip_param)99, 1.0f);
    mm_engine_destroy(e);
}

TEST(api_meters_start_at_zero) {
    mm_engine* e = mm_engine_create();
    float l = 1, r = 1;
    mm_strip_meter(e, MM_STRIP_HW1, &l, &r);
    CHECK(l == 0.0f && r == 0.0f);
    mm_bus_meter(e, MM_BUS_A, &l, &r);
    CHECK(l == 0.0f && r == 0.0f);
    mm_engine_destroy(e);
}

TEST(api_start_failure_is_reported) {
#if !defined(__APPLE__)
    mm_engine* e = mm_engine_create();
    mm_engine_set_input_device(e, MM_STRIP_HW1, "some-mic");
    mm_engine_set_output_device(e, MM_OUT_A1, "some-speaker");
    mm_engine_set_buffer_frames(e, 1);
    CHECK(mm_engine_start(e) != 0);
    CHECK(std::strlen(mm_engine_last_error(e)) > 0);
    mm_engine_status st;
    mm_engine_get_status(e, &st);
    CHECK(!st.running);
    mm_engine_stop(e);
    mm_engine_destroy(e);
    CHECK(mm_list_devices(nullptr, 0) == 0);
    CHECK(!mm_drivers_installed());
#endif
}

TEST(api_needs_restart_when_not_running) {
    mm_engine* e = mm_engine_create();
    CHECK(mm_engine_needs_restart(e));  // never started: any device change may help
    CHECK(!mm_engine_needs_restart(nullptr));
    mm_engine_destroy(e);
}

TEST(restart_ignores_unrelated_devices) {
    // HW1 = USB mic (in use), HW2 = iPhone mic (selected, missing), virtual in, A1 =
    // headphones (in use), A2 unset, B1 virtual. Values are device IDs, 0 = absent.
    const mm::RoleUids uids = {"usb-mic", "iphone-mic", MM_VIRTUAL_INPUT_ENGINE_UID,
                               "headphones", "", MM_VIRTUAL_OUTPUT_ENGINE_UID};
    const mm::RoleDevices atStart = {11, 0, 12, 13, 0, 14};
    std::map<std::string, uint32_t> present = {{"usb-mic", 11}, {MM_VIRTUAL_INPUT_ENGINE_UID, 12}, {"headphones", 13},
                                               {MM_VIRTUAL_OUTPUT_ENGINE_UID, 14}, {"airplay-tv", 15}};
    bool flag = false;
    auto restart = [&] {
        return mm::needsRestart(flag, uids, atStart, [&](const std::string& u) {
            auto it = present.find(u);
            return it == present.end() ? 0u : it->second;
        });
    };

    CHECK(!restart());
    present.erase("airplay-tv");  // unrelated device goes away
    CHECK(!restart());
    present["continuity-mic"] = 16;  // unrelated device appears
    CHECK(!restart());

    flag = true;  // in-use device died, changed rate, or coreaudiod restarted
    CHECK(restart());
    flag = false;

    present.erase("headphones");  // A1 unplugged: in use, went away
    CHECK(restart());
    present["headphones"] = 13;  // back as the same object
    CHECK(!restart());
    present["headphones"] = 17;  // same UID, new object: the old IOProc is dead
    CHECK(restart());
    present["headphones"] = 13;

    present["iphone-mic"] = 18;  // selected but missing at start: appeared
    CHECK(restart());
    present.erase("iphone-mic");

    present.erase(MM_VIRTUAL_OUTPUT_ENGINE_UID);  // driver gone
    CHECK(restart());
}

TEST(restart_present_but_unused_device_is_stable) {
    // A2 = A1 (the engine drops the duplicate) and a device the engine rejected (no
    // float format) are present at start without being connected: no restart loop.
    const mm::RoleUids uids = {"odd-format-mic", "", "", "speakers", "speakers", ""};
    const mm::RoleDevices atStart = {21, 0, 0, 22, 22, 0};
    const std::map<std::string, uint32_t> present = {{"odd-format-mic", 21}, {"speakers", 22}, {"other", 23}};
    CHECK(!mm::needsRestart(false, uids, atStart, [&](const std::string& u) {
        auto it = present.find(u);
        return it == present.end() ? 0u : it->second;
    }));
}

}  // namespace
