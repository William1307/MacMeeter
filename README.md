<div align="center">

<img src="packaging/AppIcon.png" width="128" alt="MacMeeter app icon">

# MacMeeter

**A virtual audio mixer for macOS on Apple silicon, modelled on Voicemeeter Standard.**

[![CI](https://github.com/William1307/MacMeeter/actions/workflows/ci.yml/badge.svg)](https://github.com/William1307/MacMeeter/actions/workflows/ci.yml)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)
[![Platform: macOS 13+ · Apple silicon](https://img.shields.io/badge/macOS_13%2B-Apple_silicon-555?logo=apple)](#install)
[![Latest release](https://img.shields.io/github/v/release/William1307/MacMeeter?include_prereleases&sort=semver)](https://github.com/William1307/MacMeeter/releases/latest)

[Download](#install) · [Typical setup](#typical-setup-mic--game-audio-into-discord) · [Develop](#develop)

</div>

<p align="center"><img src="docs/images/screenshot.png" width="860" alt="The MacMeeter window: two hardware input strips, the virtual input strip with a 3-band equaliser, and the output section with A1, A2, B1 and the faders for buses A and B"></p>

Voicemeeter is the Windows mixer that streamers, gamers and anyone on voice chat use to
mix a microphone with system sound and send the result to Discord, OBS or Teams. It
does not exist for the Mac. MacMeeter brings the same layout and workflow to macOS:
**3 inputs, 2 buses, 3 outputs** and a pair of virtual audio devices.

> [!NOTE]
> **Status: 0.1, early.** The engine is tested; the app needs real-world testing on
> different Macs and audio interfaces. [Bug reports](https://github.com/William1307/MacMeeter/issues) are welcome.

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

- automatic restart when a device in use is unplugged, changes rate or comes back
- drift correction and sample-rate conversion between devices, so a USB mic, the
  built-in speakers and the virtual devices can all be used together without clicks
- a menu bar item that keeps the mixer running when its window is closed
- settings saved automatically, with Load / Save / Reset in the File menu

## Install

Requires an M1 or newer Mac and macOS 13 Ventura or later.

1. Download the DMG from the [latest release](https://github.com/William1307/MacMeeter/releases/latest).
2. Drag **MacMeeter** to Applications.
3. Allow the app to open (see the note below the steps).
4. Open MacMeeter and click **Install audio driver**. macOS asks for your password,
   because the virtual devices go in `/Library/Audio/Plug-Ins/HAL`.
5. Allow microphone access when asked.

> [!IMPORTANT]
> The app is not notarized by Apple, so macOS blocks it the first time. Approve it in
> **System Settings → Privacy & Security** ("Open Anyway"), or run:
>
> ```bash
> xattr -dr com.apple.quarantine /Applications/MacMeeter.app
> ```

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

| Path | What it is |
|---|---|
| [`docs/reference.md`](docs/reference.md) | Voicemeeter Standard's behaviour, which is the reference for this project, and what is done |
| [`docs/architecture.md`](docs/architecture.md) | the engine, clocking and real-time rules |
| [`engine/`](engine) | C++17 mixer, DSP, drift-correcting rings and the CoreAudio backend, behind a small C API ([`MacMeeterEngine.h`](engine/include/MacMeeterEngine.h)) |
| [`Sources/MacMeeter/`](Sources/MacMeeter) | the SwiftUI app |
| [`driver/`](driver) | builds the virtual devices from [BlackHole](https://github.com/ExistentialAudio/BlackHole) |

## Uninstall

Mixer menu → **Uninstall Audio Driver…**, then delete the app and
`~/Library/Application Support/MacMeeter`.

## Credits

<a href="https://github.com/William1307"><img src="https://github.com/William1307.png?size=80" width="44" alt="@William1307 on GitHub" align="left"></a>

**FAUVETTE Kristofer W.** ([@William1307](https://github.com/William1307))<br>
Author and maintainer

<br clear="left">

The virtual audio devices are built from [BlackHole](https://github.com/ExistentialAudio/BlackHole)
by Existential Audio. See all [contributors](https://github.com/William1307/MacMeeter/graphs/contributors).

## License

GPL-3.0-or-later. The virtual devices are built from BlackHole by Existential Audio,
which is GPL-3.0. The app icon is original.

MacMeeter is an independent project. It is inspired by Voicemeeter and is **not
affiliated with or endorsed by VB-Audio Software**. Voicemeeter is a trademark of its
owner.
