# Reference: how Voicemeeter Standard behaves

This document describes the behaviour of **Voicemeeter Standard** (VB-Audio, Windows),
which MacMeeter uses as its reference, the same way edupymac uses EduPython.
It is written from the public user manual and the voicemeeter.com product pages,
in our own words. MacMeeter is an independent project and is not affiliated with
VB-Audio. Do not copy VB-Audio artwork, skins, logos, or text into this repository.

When behaviour in MacMeeter differs on purpose, it is listed under **macOS adaptation**.
The **Status** column tracks what the current code does:
`done` (implemented), `partial`, `planned`.

---

## 1. The big picture

Voicemeeter Standard is a small mixing desk with **3 inputs** and **3 outputs**.

| Inputs (strips)          | Kind      | Typical use              |
|--------------------------|-----------|--------------------------|
| Hardware input 1         | physical  | microphone               |
| Hardware input 2         | physical  | second mic, line-in      |
| Virtual input            | software  | system sound, apps, game |

| Outputs                  | Kind      | Fed by  |
|--------------------------|-----------|---------|
| A1 (main hardware out)   | physical  | bus A   |
| A2 (second hardware out) | physical  | bus A (A1 and A2 carry the same signal) |
| B1 (virtual output)      | software  | bus B   |

Every strip has two routing buttons, **A** and **B**. A strip can go to either bus,
to both, or to neither. By default a strip goes to both.

Typical setup: microphone on input 1, sent to B only. System sound on the virtual
input, sent to A and B. Headphones on A1. A chat app (Discord, Teams) records from
the virtual output B1, so the other people hear the mic and the system sound,
while you hear only the system sound.

## 2. Virtual devices

| Voicemeeter (Windows)        | MacMeeter (macOS)            | Direction for other apps |
|------------------------------|------------------------------|--------------------------|
| "Voicemeeter Input" (VAIO)   | **MacMeeter Input**          | apps *play* to it        |
| "Voicemeeter Output" (VAIO)  | **MacMeeter Output**         | apps *record* from it    |

- On Windows the virtual input takes up to 8 channels and the virtual output gives 8
  (only the first 2 are metered).
- **macOS adaptation:** the virtual devices are CoreAudio HAL plug-ins built from
  BlackHole (GPL-3.0). Each one is a pair: a visible device for apps and a hidden
  mirror device that only the MacMeeter engine opens. v0.1 builds them as
  **2 channels** (stereo). 8 channels is planned. Status: `done` (2 ch).
  The build script patches BlackHole so a sample-rate change also reaches the HAL for
  the hidden device (upstream only notifies the visible one).
- Setting *MacMeeter Input* as the macOS sound output (System Settings → Sound)
  sends all system sound into the virtual input strip.

## 3. Hardware input strips (1 and 2)

| Control | Behaviour | Range / default | Status |
|---|---|---|---|
| Device selector | Click the strip title to pick an input device. The strip takes the first two channels (a mono device feeds both sides). | none selected | `done` |
| Intellipan, "voice" mode | 2D pad. Horizontal axis is a stereo position, vertical axis is a "colour" (tone) change. | x −0.5…+0.5, y 0…1 | `partial`: x = pan; y = tone tilt using the strip EQ |
| Intellipan, 3D mode | Binaural positioning (right-click to switch). | | `planned` |
| Audibility knob | One knob for a voice compressor and a noise gate: higher values make the voice louder and more even, and cut background noise between words. | 0…10, default 0 | `done` (approximation, see §7) |
| Gain fader | Strip level. Double-click resets. | −60…+12 dB, default 0 dB | `done` |
| Meter | Peak level of the strip. | | `done` (post-fader) |
| Mono | Sums left and right. | off | `done` |
| Solo | While any strip is soloed, only soloed strips are heard. | off | `done` |
| Mute | Silences the strip on both buses. | off | `done` |
| A / B | Sends the strip to bus A and/or bus B. | both on | `done` |
| Strip menu | Reset, copy/paste, load/save one strip. | | `planned` |

## 4. Virtual input strip

| Control | Behaviour | Range / default | Status |
|---|---|---|---|
| Equaliser | 3 bands: bass, medium, treble. | −12…+12 dB each, default 0 | `done` |
| Gain fader | | −60…+12 dB, default 0 dB | `done` |
| Meter | | | `done` |
| Solo, Mute, A, B | Same as hardware strips. | | `done` |
| Mute Center (MC) | Removes the centre channel in multichannel content. | | `planned` (needs 8 ch) |

## 5. Output section

| Control | Behaviour | Range / default | Status |
|---|---|---|---|
| A1 device selector | Main hardware output. **A1 is the master clock**: its sample rate becomes the engine rate. | none | `done` |
| A2 device selector | Second hardware output, same signal as A1. | none | `done` |
| Bus A fader | Output level of bus A. | −60…+12 dB, default 0 | `done` |
| Bus B fader | Output level of bus B (virtual output). | −60…+12 dB, default 0 | `done` |
| Mono | Mono sum on the bus. | off | `done` |
| Mute | Silences the bus. | off | `done` |
| Meters | Peak level per bus. | | `done` |
| Bus modes | Normal, mix-down, stereo repeat, composite. | | `planned` |

**Clock rule.** The device on A1 drives the engine. When A1 is empty, Voicemeeter
runs on an internal clock. **macOS adaptation:** with A1 empty, MacMeeter uses the
virtual output (B1) as the clock instead, so the virtual devices keep working with no
hardware output selected.

**Sample rates.** The engine supports 32 to 192 kHz, set by A1. Devices running at a
different rate are resampled. MacMeeter also resamples to absorb the small clock
drift between devices (see `docs/architecture.md`).

## 6. Menu and system settings

| Feature | Behaviour | Status |
|---|---|---|
| Restart audio engine | Stops and restarts all devices. | `done` (⌘R) |
| Auto-restart | Restarts the engine when a device is plugged or unplugged. | `done` (only when a device in use goes away, dies or changes rate, the audio service restarts, or a selected missing device appears; other devices do not interrupt audio) |
| Load / Save / Reset settings | Settings file. | `done` (JSON, not XML) |
| Load settings at start | Restores the last state on launch. | `done` |
| System tray | Runs in the tray. | `done` (menu bar item) |
| Run at startup | Starts with the OS. | `planned` (Login Items) |
| Always on top | | `done` |
| Buffer size | 128…2048 samples per device type. | `done` (one value for all devices) |
| Output delay | 0…500 ms per output. | `planned` |
| Presets / scenes | 64 scenes, recall with F-keys. | `planned` |
| Macro buttons | Scripted buttons. | `planned` |
| Remote API | Text commands such as `Strip(0).Gain=-10;`. | `planned` |
| MIDI mapping | | `planned` |
| VBAN network audio | UDP port 6980. | `planned` |
| Windows volume keys hook | | `planned` (media keys) |

## 7. Notes on approximations

- **Audibility.** VB-Audio does not publish the exact curve. MacMeeter maps the
  knob value *k* (0…10) to: compressor threshold `−3·k dB`, ratio `1 + 0.3·k`,
  automatic make-up gain `+0.9·k dB`, and a gate at `−75 + 2.5·k dB`
  (off at k = 0). Tune by ear against the original if you have a Windows PC.
- **Intellipan colour axis.** Approximated by a tilt EQ: moving up brightens
  (treble up, bass down, up to ±6 dB).
- Meters in MacMeeter are peak meters with a 20 dB/s fall-off drawn by the UI.
