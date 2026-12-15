# CLAUDE.md

MacMeeter is a virtual audio mixer for macOS (Apple silicon), modelled on
**Voicemeeter Standard** for Windows. Same idea as edupymac: match the original's
workflow, as an independent GPL-3.0 project.

## Source of truth

- `docs/reference.md` describes how Voicemeeter Standard behaves and which parts are
  `done`, `partial` or `planned`. Update the status column when you change behaviour.
- `docs/architecture.md` explains the clocking and real-time rules. Read it before
  touching `engine/`.

## Layout

- `driver/` builds the two virtual devices from a pinned BlackHole release (GPL-3.0).
  Do not vendor BlackHole sources into the repo; the script clones and checks the commit.
- `engine/` is the C++17 engine. `include/MacMeeterEngine.h` is the only API Swift uses.
- `Sources/MacMeeter/` is the SwiftUI app. `MixerModel` owns the engine and settings.
- `packaging/` and `scripts/package_macos.sh` produce the DMG. `packaging/dmg_background.swift` draws its
  install window background; the script lays the window out in Finder (needs Finder automation).

## Commands

```bash
# Engine tests (fast, also run on Linux in CI)
cmake -S engine -B build/engine && cmake --build build/engine -j && ctest --test-dir build/engine --output-on-failure

# Virtual drivers -> build/drivers/*.driver, then install them (asks for sudo)
driver/build_drivers.sh
driver/install_drivers.sh            # --uninstall to remove

# Run the app from the terminal (Terminal needs microphone permission)
swift run MacMeeter

# Release DMG -> dist/MacMeeter-<version>.dmg
scripts/package_macos.sh
```

## Rules

- **Audio thread code is real-time**: no allocation, locks, Objective-C/Swift calls,
  logging or system calls in `ioProc` or anything it calls. Preallocate in
  `configure()` / `prepare()`. UI to audio communication goes through atomics only.
- Add a test in `engine/tests/` for every engine change. Run the sanitizer builds
  (see `.github/workflows/ci.yml`) for anything touching rings or threads.
- Keep the C API plain C (`extern "C"`, no C++ types in the header).
- The app targets macOS 13+, Apple silicon, Swift 5 language mode.
- Never use VB-Audio names, logos, skins or manual text in the UI or docs.
  "Voicemeeter" appears only where we say what MacMeeter is modelled on.
- Settings are JSON in `~/Library/Application Support/MacMeeter/settings.json`.

## Known gaps / next steps

See the `planned` rows in `docs/reference.md`. The main ones: 8-channel virtual input,
Intellipan 3D mode, presets, remote API, run at login, output delays, a driver icon of
our own (the drivers still use BlackHole's icon file).
