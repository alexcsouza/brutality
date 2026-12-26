# BruteSeq

## Purpose

BruteSeq is an unofficial native Linux desktop sequence editor for the Arturia MicroBrute.
It reads, edits, and writes the instrument's eight internal sequences and global clock
settings over USB MIDI SysEx, reads and writes portable `.mbseq` files, previews patterns
with a built-in synth, and includes a virtual MicroBrute so the whole application can be
used without hardware.

## Tech Stack

- **Language:** C++17
- **Build system:** CMake 3.16+ with Ninja or Make
- **UI:** SDL2 + Dear ImGui 1.91.9b (vendored under `third_party/imgui/`)
- **MIDI / audio:** ALSA sequencer (`libasound2`) and optional native PipeWire MIDI
  (`libpipewire-0.3`) for hardware SysEx, SDL audio for the optional preview synth
- **Platform:** Linux
- **Tests:** Headless C++ core test suite (`tests/test_core.cpp`, 141 checks) run through
  CTest
- **Version:** 1.0.0 (`BRUTESEQ_VERSION` compile definition)

## Project Conventions

- Core logic lives in the `bruteseq_core` static library (`sequence`, `protocol`,
  `alsa_midi`, `pipewire_midi`, `mock_midi`, `midi_engine`, `audio_preview`) and must
  remain usable without a GUI.
- The application target (`bruteseq`) contains SDL/ImGui bootstrap and UI code
  (`main.cpp`, `app.cpp`, `app_ui*.cpp`, `ui_kit.cpp`, `paths.cpp`).
- All MIDI I/O is executed on the `MidiEngine` worker thread; the UI only enqueues
  `Command` values and polls `OpResult` values so USB timeouts never freeze rendering.
- Domain values use the `mb` namespace. Sequence slots are 0-based internally (0–7) and
  displayed 1-based as sequences 01–08.
- MIDI note numbers are 1–126, rests are `0x7F` (127), and `0x00` is the end/padding
  marker on the wire and in raw dumps. Note names use C4 = MIDI 60.
- `.mbseq` files are plain text written with CRLF line endings and `x` for rests.
- SysEx frames include their leading `F0` and trailing `F7` bytes. Arturia manufacturer ID
  is `00 20 6B`.
- Build output is placed in `build/`; `bruteseq` and `bruteseq_tests` are emitted at the
  root of the build directory. Bundled fonts are copied next to the build binary.

## Domain Context

- **Project:** an array of exactly 8 `Sequence` values.
- **Sequence:** up to 64 steps, each a note (1–126) or rest (127), plus a length (0–64).
- **DeviceSettings:** MicroBrute global clock settings:
  - step length parameter `0x38`: `4` = 1/4, `8` = 1/8, `16` = 1/16, `32` = 1/32
  - gate length parameter `0x36`: `1` = short, `2` = medium, `3` = long
  - clock sync parameter `0x3C`: `0` = auto, `1` = internal, `2` = external
- **Demo device:** an in-process virtual MicroBrute with firmware `1.0.3.2`, the eight
  built-in demo patterns, and default settings (step 16, gate 2, sync auto). Port ID
  `demo:virtual` uses this backend.
- **Unsent changes:** edits mark a sequence as modified relative to the device; `Send`
  writes either all modified sequences or the selected sequence when none are modified.
  File dirty state (`docDirty`) is tracked separately for save prompts.

## Important Constraints

- No hardware or audio device is required to build, test, or run the application:
  hardware failures must surface cleanly and the app must remain usable with the virtual
  device or with audio disabled.
- Destructive actions (device read over dirty edits, open over dirty edits, quit with
  unsaved changes) require explicit confirmation and must be cancellable with `Esc`.
- Saving from the built-in file browser must never overwrite an existing file.
- Invalid `.mbseq` input and failed device transactions must return descriptive,
  line-numbered or user-facing errors without partially clobbering the editor state.
- The UI is designed for 1500×940, must remain usable down to 1240×820, and side panes
  scroll when content overflows.

## External Dependencies

- SDL2 (`sdl2` via pkg-config)
- ALSA (`alsa` via pkg-config)
- PipeWire (`libpipewire-0.3` via pkg-config, optional)
- Vendored Dear ImGui (MIT, `third_party/imgui/LICENSE.txt`)
- Bundled fonts in `assets/fonts/`: Barlow Semi Condensed, IBM Plex Sans, JetBrains Mono
  (SIL Open Font License, license files alongside)

## Commands

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build --prefix /usr/local
```

## Non-Goals

- BruteSeq is not affiliated with, endorsed by, or supported by Arturia.
- Windows and macOS support are not part of the current project.
- The preview synth is an auditioning aid, not a full MicroBrute emulation.
