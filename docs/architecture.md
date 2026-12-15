# Architecture

```
            other apps                                  other apps
   (Music, Safari, games, system)               (Discord, Teams, OBS, QuickTime)
                 |  play to                                    ^  record from
                 v                                             |
      +---------------------+                      +----------------------+
      |  "MacMeeter Input"  |  BlackHole-based     |  "MacMeeter Output"  |
      |  visible, out only  |  HAL drivers         |  visible, in only    |
      +---------+-----------+  (driver/)           +----------^-----------+
                | loopback                                    | loopback
      +---------v-----------+                      +----------+-----------+
      | "... Input (Engine)"|                      | "... Output (Engine)"|
      |  hidden, in only    |                      |  hidden, out only    |
      +---------+-----------+                      +----------^-----------+
                |                                             |
   mic 1 ---+   |                                             |
   mic 2 ---+   |        MacMeeter.app  (engine/ + Sources/)  |
            v   v                                             |
         [ strip 1 ][ strip 2 ][ virtual strip ]              |
              \          |          /                         |
               +---- bus A ----+  +---- bus B ----------------+
                       |
              A1 (headphones), A2 (speakers)
```

## Layers

| Layer | Where | Language | Notes |
|---|---|---|---|
| Virtual devices | `driver/build_drivers.sh` | C (BlackHole) | Pinned BlackHole release with MacMeeter names. Each driver is a visible device plus a hidden mirror. The build patches BlackHole so a sample-rate change is also requested for the hidden device; otherwise the HAL keeps the rate it had when the driver loaded (48 kHz by default). |
| Mixer and DSP | `engine/src/mixer.*`, `dsp.hpp` | C++17 | Platform-independent, unit-tested on Linux and macOS. |
| Clock domains | `engine/src/engine_core.*`, `drift_reader.hpp`, `ring_buffer.hpp` | C++17 | Rings and drift-correcting resamplers between devices. |
| CoreAudio backend | `engine/src/backend_coreaudio.cpp` | C++17 | One IOProc per device. |
| C API | `engine/include/MacMeeterEngine.h`, `engine/src/api.cpp` | C | The only thing Swift sees. |
| App | `Sources/MacMeeter/` | Swift, SwiftUI | Window, menu bar item, settings, driver installer. |

## Clocking

Every audio device has its own crystal, so two devices never run at exactly the same
speed, and they may also use different sample rates (a 44.1 kHz USB mic with 48 kHz
speakers).

1. The **clock device** (A1, or the virtual output when A1 is empty) calls
   `EngineCore::renderMaster()` once per IO cycle. That is where the mix happens, at
   the clock device's rate (the "engine rate").
2. Every other **input** device pushes its audio into a lock-free ring
   (`pushInput`). The clock device reads it through a `DriftReader`.
3. Every other **output** device pulls from a ring that the clock device fills
   (`pullOutput`), also through a `DriftReader`.
4. A role that lives on the clock device itself is **direct**: no ring, no extra
   delay.

`DriftReader` resamples by `deviceRate / engineRate × (1 + adjustment)`, with 4-point
Hermite interpolation. A PI controller sets the adjustment from the ring's smoothed
fill level, keeping it near `producer block + consumer block + 96` frames. The
adjustment is capped at ±0.5 %. Real clock drift is usually under ±0.01 % (100 ppm);
the integral term learns drift comfortably up to about ±700 ppm, even when the reader
only knows the nominal rates. ±1000 ppm is the limit (a producer that slow leaves only
a few frames of margin while the integral catches up; −1500 ppm gives dropouts).

A reader starts at **twice** the target fill, and older audio beyond that is dropped.
It does the same when it restarts after an underrun, and after a consumer stall (fill
above `3 × target + 64`). Devices do not start cleanly: the clock device (Bluetooth
especially) often runs its first cycles back to back and then a late one, while the
other devices have already been running. Starting at the bare target left about 2 ms
of margin for that and cost one dropout per ring at every engine start. The
proportional term then eases the fill down to the target over 10 to 30 s, adjusting
pitch by at most 0.2 %, so the extra latency (one target, about 25 ms at 512 frames)
only exists while the engine starts.

During that **settling window** the integral is held, so it does not wind up on the
cushion and undershoot the target later. The window ends when the fill is within 25 %
of the target, or after three proportional time constants (`3 × target / (ratio ×
Kp)` frames, about 40 s at 512 frames). The integral (the learned drift) is kept
across restarts, and a restart never extends a window that is still open. A consumer
that keeps stalling keeps restarting at the start cushion, so its latency stays near
1.75 to 2 × target instead of 1 × target. If a ring runs dry anyway, the reader
outputs silence until it is back at the start fill and counts an underrun ("dropouts"
in the UI).

A ring also waits until the devices on **both** of its sides run at their nominal rate
(`RateWatch`): each IOProc passes the HAL's host time of its cycle, and a device counts
as settled once it delivered its nominal rate within 1 % over a 0.4 s block (or after
3 s at most). A 0.4 s block cannot fail on ±2 ms of callback time jitter. While a ring
waits, its reader keeps it trimmed to the start fill, so it starts with recent audio.
The hidden virtual devices need this. Measured after every start: the HAL runs their
callbacks at 48 kHz timing on a 44.1 kHz device for about 0.8 s (8.8 % fast, up to
~60 ms ahead), then one callback interval is 68.6 ms instead of 11.6 ms, then 2 % fast
for ~0.3 s, then one interval of 25.1 ms, and only then it keeps time. The average rate
is right, so this is a phase excursion, not drift: a ring started inside it is
overfilled or drained by the early callbacks and the pauses, far beyond what the
±0.5 % controller or the start cushion can absorb. The HAL's rate scalar would not help
either: it describes the fast phase, not the pause that follows. The cause was in
BlackHole: a rate change asked the HAL to reconfigure only the visible device
(`RequestDeviceConfigurationChange(..., kObjectID_Device, ...)`), so the HAL kept the
hidden mirror at the rate it had when the driver loaded (48 kHz by default; its rate
scalar read 1.0857 = 48000 / 44100 once converged) and corrected the timing only at
each zero time stamp (every 16384 frames). The driver build now patches this (see the
"Virtual devices" row in [Layers](#layers) and `driver/build_drivers.sh`); with patched
drivers the hidden devices keep 11.4 to 11.8 ms callback intervals from the first callback
at 44.1 kHz / 512 frames, with a rate scalar of 1.0 (measured on 3 of 3 starts). `RateWatch`
stays as a safety net for drivers built before the patch and for any device with a
similar start-up transient. The cost is that a ring starts 0.4 to 0.8 s after its devices
settle: about 1.7 s after start for the virtual devices and about 0.4 s for real
devices. When A1 is empty, the hidden output device (B1) is the clock, so every
non-direct ring waits for it. There is no extra latency.

The tests in `engine/tests/test_main.cpp` simulate ±200 ppm drift, ±1000 and +3000 ppm
drift with only the nominal ratio known, 44.1 → 48 kHz and 96 → 48 kHz for minutes of
audio, a Bluetooth-style clock start-up, and the virtual devices' start-up timing as
measured. They check that there are no underruns, that
latency stays bounded and settles on target, and that pitch is preserved.

## Real-time rules

Code that runs in an IOProc (`ioProc`, `EngineCore::pushInput / renderMaster /
pullOutput`, `Mixer::process`, everything in `dsp.hpp`, `DriftReader::read`) must not:
allocate memory, take locks, call Objective-C or Swift, log, or wait. All buffers are
sized in `configure()` / `prepare()` before IO starts. The UI talks to the audio
thread only through atomics (parameters and meters).

## Lifecycle

`mm_engine_start` stops everything, resolves the routing to devices, picks the clock,
sets buffer sizes, matches the virtual devices' rate to the clock, configures the core,
then starts the IOProcs (clock device last). It also remembers which
device object each role UID (HW1, HW2, A1, A2 and the two hidden virtual devices)
resolved to, or that it was absent.

Device list changes, a coreaudiod restart, a device dying, or a sample rate change on a
device in use all call the app's device-change callback. The app waits 0.4 s for things to settle,
refreshes its device menus, then asks `mm_engine_needs_restart`. That is true only if
a device in use died or changed rate (flagged by the per-device listener), coreaudiod
restarted (every device object is rebuilt, possibly with the same IDs), or a role's
UID now resolves to a different object than at the start (`needsRestart` in
`backend.hpp`): an in-use device was unplugged or replaced, or a selected device that
was missing is back. Unrelated devices
(AirPlay targets, Continuity microphones, other apps' aggregate devices) appearing or
disappearing do not restart the engine, so audio carries on. When the engine is not
running, any change triggers a start attempt.
