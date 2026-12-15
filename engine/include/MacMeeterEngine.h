// SPDX-License-Identifier: GPL-3.0-or-later
// MacMeeter engine: plain C API used by the Swift app.
//
// Threading: every function may be called from the main thread. Parameter setters
// and meter readers are lock-free and may be called while the engine is running.
// mm_engine_start / mm_engine_stop must not be called from an audio thread.
#ifndef MACMEETER_ENGINE_H
#define MACMEETER_ENGINE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MM_NUM_STRIPS 3
#define MM_NUM_BUSES 2
#define MM_NUM_OUTPUTS 3
#define MM_STR_LEN 256

/* Visible devices (what other apps see) and hidden engine-side mirrors. */
#define MM_VIRTUAL_INPUT_UID         "MacMeeter Input_UID"
#define MM_VIRTUAL_INPUT_ENGINE_UID  "MacMeeter Input_2_UID"
#define MM_VIRTUAL_OUTPUT_UID        "MacMeeter Output_UID"
#define MM_VIRTUAL_OUTPUT_ENGINE_UID "MacMeeter Output_2_UID"

typedef enum { MM_STRIP_HW1 = 0, MM_STRIP_HW2 = 1, MM_STRIP_VIRTUAL = 2 } mm_strip;
typedef enum { MM_BUS_A = 0, MM_BUS_B = 1 } mm_bus;
typedef enum { MM_OUT_A1 = 0, MM_OUT_A2 = 1, MM_OUT_B1 = 2 } mm_output;

/* Strip parameters. Booleans use 0.0 / 1.0. */
typedef enum {
    MM_STRIP_GAIN_DB = 0,    /* -60 .. +12, default 0 */
    MM_STRIP_PAN,            /* -0.5 (left) .. +0.5 (right), default 0 */
    MM_STRIP_TONE,           /* -1 (dark) .. +1 (bright), default 0 (Intellipan colour axis) */
    MM_STRIP_EQ_LOW_DB,      /* -12 .. +12, default 0 */
    MM_STRIP_EQ_MID_DB,      /* -12 .. +12, default 0 */
    MM_STRIP_EQ_HIGH_DB,     /* -12 .. +12, default 0 */
    MM_STRIP_AUDIBILITY,     /* 0 .. 10, default 0 (hardware strips only) */
    MM_STRIP_MUTE,
    MM_STRIP_SOLO,
    MM_STRIP_MONO,
    MM_STRIP_ROUTE_A,        /* default 1 */
    MM_STRIP_ROUTE_B,        /* default 1 */
    MM_STRIP_PARAM_COUNT
} mm_strip_param;

typedef enum {
    MM_BUS_GAIN_DB = 0,      /* -60 .. +12, default 0 */
    MM_BUS_MUTE,
    MM_BUS_MONO,
    MM_BUS_PARAM_COUNT
} mm_bus_param;

typedef struct {
    char uid[MM_STR_LEN];
    char name[MM_STR_LEN];
    int input_channels;
    int output_channels;
    double sample_rate;
    bool is_virtual;         /* one of the visible MacMeeter devices */
} mm_device_info;

typedef struct {
    bool running;
    double sample_rate;      /* engine rate, set by the clock device */
    int buffer_frames;
    char clock_device[MM_STR_LEN];
    bool strip_connected[MM_NUM_STRIPS];
    bool output_connected[MM_NUM_OUTPUTS];
    unsigned underruns;      /* total since start, all ports */
} mm_engine_status;

typedef struct mm_engine mm_engine;

/* Devices ---------------------------------------------------------------- */

/* Fills up to max_count entries (hidden engine devices are skipped).
   Returns the number of devices available, which may exceed max_count. */
int mm_list_devices(mm_device_info* out, int max_count);

/* True when both MacMeeter virtual drivers are loaded by CoreAudio. */
bool mm_drivers_installed(void);

/* Called (on a CoreAudio thread) whenever devices appear or disappear, and when a
   device the engine uses dies or changes sample rate. Most device-list changes do not
   concern the engine: check mm_engine_needs_restart before restarting. */
typedef void (*mm_device_change_fn)(void* context);
void mm_set_device_change_callback(mm_device_change_fn fn, void* context);

/* Engine ----------------------------------------------------------------- */

mm_engine* mm_engine_create(void);
void mm_engine_destroy(mm_engine* engine);

/* Routing takes effect at the next mm_engine_start. NULL or "" = no device.
   Only MM_STRIP_HW1/HW2 and MM_OUT_A1/A2 are selectable; the virtual strip and
   B1 always use the MacMeeter virtual devices. */
void mm_engine_set_input_device(mm_engine* engine, mm_strip strip, const char* uid);
void mm_engine_set_output_device(mm_engine* engine, mm_output output, const char* uid);
void mm_engine_set_buffer_frames(mm_engine* engine, int frames);   /* 64 .. 2048, default 512 */

/* Stops if running, then opens every configured device. Returns 0 on success.
   On failure the engine is stopped and mm_engine_last_error explains why. */
int mm_engine_start(mm_engine* engine);
void mm_engine_stop(mm_engine* engine);
const char* mm_engine_last_error(const mm_engine* engine);
/* True when a restart is needed since the last mm_engine_start: a device in use died,
   went away, was replaced or changed sample rate, the audio service restarted, or a
   selected device that was missing is back.
   Unrelated devices coming and going return false. Always true when not running. */
bool mm_engine_needs_restart(const mm_engine* engine);
void mm_engine_get_status(const mm_engine* engine, mm_engine_status* out);

/* Mixer parameters and meters (lock-free) --------------------------------- */

void mm_strip_set(mm_engine* engine, mm_strip strip, mm_strip_param param, float value);
float mm_strip_get(const mm_engine* engine, mm_strip strip, mm_strip_param param);
void mm_bus_set(mm_engine* engine, mm_bus bus, mm_bus_param param, float value);
float mm_bus_get(const mm_engine* engine, mm_bus bus, mm_bus_param param);

/* Peak since the previous call, linear (1.0 = 0 dBFS). */
void mm_strip_meter(mm_engine* engine, mm_strip strip, float* left, float* right);
void mm_bus_meter(mm_engine* engine, mm_bus bus, float* left, float* right);

#ifdef __cplusplus
}
#endif

#endif /* MACMEETER_ENGINE_H */
