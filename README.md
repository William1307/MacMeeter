# MacMeeter

**A virtual audio mixer for macOS on Apple silicon, modelled on Voicemeeter Standard.**

Voicemeeter is the Windows mixer that streamers, gamers and anyone on voice chat use to
mix a microphone with system sound and send the result to Discord, OBS or Teams. It
does not exist for the Mac. MacMeeter brings the same layout and workflow to macOS:
3 inputs, 2 buses, 3 outputs and a pair of virtual audio devices.

> Status: **0.1, early.** The engine is tested; the app needs real-world testing on
> different Macs and audio interfaces. Bug reports are welcome.

## What it does

| Inputs | | Outputs | |
|---|---|---|---|
| Hardware input 1 | your microphone | **A1** | headphones (main output, sets the clock) |
| Hardware input 2 | a second mic or line-in | **A2** | speakers (same mix as A1) |
| Virtual input | **MacMeeter Input**, which apps play into | **B1** | **MacMeeter Output**, which apps record from |

Each input strip has **A** and **B** buttons to choose which bus it goes to, plus:

- a gain fader (−60 to +12 dB), peak meter, **Mute**, **Solo** and **Mono**
- hardware strips: a 2D pad (stereo position and voice colour) and an
  **Audibility** knob (compressor and noise gate for voice)
- virtual strip: a 3-band equaliser (bass, mid, treble)

Buses A and B have their own fader, meter, Mute and Mono. MacMeeter also has:

- automatic restart when you plug or unplug a device
- drift correction and sample-rate conversion between devices, so a USB mic, the built-in speakers
  and the virtual devices can all be used together without clicks
- a menu bar item that keeps the mixer running when its window is closed
- settings saved automatically, with Load / Save / Reset in the File menu

## Install

1. Download the DMG from the [latest release](../../releases/latest).
2. Drag **MacMeeter** to Applications.
3. The app is not notarized by Apple, so macOS blocks it the first time. Approve it in
   **System Settings → Privacy & Security** ("Open Anyway"), or run:
   ```bash
   xattr -dr com.apple.quarantine /Applications/MacMeeter.app
   ```
4. Open MacMeeter and click **Install Audio Driver**. macOS asks for your password,
   because the virtual devices go in `/Library/Audio/Plug-Ins/HAL`.
5. Allow microphone access when asked.

Requires an M1 or newer Mac and macOS 13 Ventura or later.

## Typical setup (mic + game audio into Discord)

1. **Hardware Input 1**: choose your microphone. Turn **A** off and leave **B** on, so
   you don't hear yourself.
2. **A1**: choose your headphones.
3. In **System Settings → Sound**, set the output to **MacMeeter Input**. All system
   sound now goes to the virtual strip, which is on A (you hear it) and B.
4. In Discord, set the input device to **MacMeeter Output**. Your friends hear bus B:
   your mic plus the game.

The same works for OBS (add an audio input capture of *MacMeeter Output*), Zoom,
Teams or QuickTime screen recordings.

## Develop

```bash
# engine tests
cmake -S engine -B build/engine && cmake --build build/engine -j && ctest --test-dir build/engine

# virtual drivers (needs Xcode), then install them
driver/build_drivers.sh && driver/install_drivers.sh

# run the app
swift run MacMeeter

# build dist/MacMeeter-<version>.dmg
scripts/package_macos.sh
```

- `docs/reference.md` describes Voicemeeter Standard's behaviour, which is the
  reference for this project, and tracks what is done.
- `docs/architecture.md` explains the engine, clocking and real-time rules.
- `engine/`: C++17 mixer, DSP, drift-correcting rings and the CoreAudio backend,
  behind a small C API (`engine/include/MacMeeterEngine.h`).
- `Sources/MacMeeter/`: the SwiftUI app.
- `driver/`: builds the virtual devices from [BlackHole](https://github.com/ExistentialAudio/BlackHole).

## Uninstall

Mixer menu → **Uninstall Audio Driver…**, then delete the app and
`~/Library/Application Support/MacMeeter`.

## License

GPL-3.0-or-later. The virtual devices are built from BlackHole by Existential Audio,
which is GPL-3.0. The app icon is original.

MacMeeter is an independent project. It is inspired by Voicemeeter and is **not
affiliated with or endorsed by VB-Audio Software**. Voicemeeter is a trademark of its
owner.
