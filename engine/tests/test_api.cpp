// SPDX-License-Identifier: GPL-3.0-or-later
// C API tests that need no audio hardware.
#include <cstring>

#include "MacMeeterEngine.h"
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

}  // namespace
