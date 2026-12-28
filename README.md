# Brutality

**Unofficial Arturia MicroBrute sequence editor for Linux.**

Brutality is a native C++ desktop application (SDL2 + Dear ImGui) that reads, edits, and
writes the eight internal sequences of an Arturia MicroBrute over USB using raw MIDI SysEx.
It also opens and saves portable `.mbseq` sequence files, and ships with a built-in virtual
MicroBrute so you can try everything without hardware attached.

Created with AI and used as a experiment on SDD (Spec Driven Development).


![Brutality main window](docs/screenshot.png)

> Brutality is an independent community project. It is not affiliated with, endorsed by, or
> supported by Arturia. "MicroBrute" is a trademark of its respective owner.

---

## Features

- **Read / write sequences over USB** — pulls all 8 sequences (up to 64 steps each) plus the
  device clock settings from the MicroBrute, and writes edited sequences back. Every write is
  confirmed in the activity log and the device badge tracks how many sequences are pending.
- **Sequence list with editable names** — all eight sequences live in one sidebar container
  with pattern previews, step/note counts, modified indicators, and editable names
  (double-click a name or use the header pencil). Names are stored in `.mbseq` projects as
  optional comment metadata and are not written to the MicroBrute.
- **Collapsible containers** — every sidebar, center, and inspector panel has a
  minimize/expand chevron in its header; collapsed panels reduce to a compact title bar so
  the workspace can be arranged around the current task.
- **Draggable side containers** — drag the vertical grips between the left/center and
  center/right columns to resize the sidebar and inspector; double-click a grip to restore
  the automatic responsive widths.
- **Dockable containers** — drag the dotted grip in any container header to dock it above
  or below another container: sidebar and inspector containers can dock vertically or
  between the left and right columns, while center containers dock vertically only. The
  layout (order, minimized state, and side widths) is persisted in the hidden text file
  `~/.brutality-layout`.
- **Step grid** — inspect and edit steps 1–64 across all four 16-step rows, with rest tiles,
  note names, MIDI numbers, and per-sequence length (8 / 16 / 32 / 64). Double-click toggles
  between note and rest; editing past the end extends the sequence.
- **Pitch lane** — piano-roll view under the grid; click or drag across it to draw notes
  directly, with the selected step highlighted.
- **Inspector** — note/rest toggle, pitch steppers (±1 / ±12 semitones), step audition,
  length, transpose-all, reverse, rotate, and clear.
- **Clock settings** — edit step length (1/4, 1/8, 1/16, 1/32), gate length
  (short / medium / long), and clock sync (auto / internal / external) straight on the device.
  Changing a setting in demo mode updates the virtual device immediately.
- **Pattern preview** — built-in synth preview with play/pause, stop, step audition, tempo
  control (40–220 BPM, follows the device step length), and a visual playhead.
- **Play directly on the MicroBrute synth** — switch the transport output to **Synth** to
  send the edited sequence as live MIDI notes over USB/MIDI to the connected MicroBrute.
  The same tempo, step length, gate length, loop, and audition controls apply, and nothing
  is written to or saved in the device's internal sequence memory.
- **MIDI input step entry** — arm **MIDI In** in the inspector and play notes on the
  connected MicroBrute: each Note On writes that pitch to the selected step, extends the
  sequence when past the current end, and advances to the next step. Each note is undoable;
  disarm MIDI In to return to normal editing.
- **QWERTY keyboard step entry** — arm **Keys In** in the inspector to enter notes from
  the computer keyboard with a piano layout (`A W S E D F T G Y H U J K O L P ;` from C4
  upward). Each key writes the note to the selected step and advances; `[` and `]` shift
  the keyboard octave. Text fields and Ctrl/Alt shortcuts keep priority while armed.
- **Files** — open and save `.mbseq` files, drag-and-drop a file onto the window, and a
  built-in file browser with folder navigation. Unsaved changes are flagged per sequence and
  globally; closing, reading, or opening over a dirty document asks first.
- **Undo / redo** with an 80-state history for all edits.
- **Activity log** — live timestamped MIDI/SysEx traffic, with Copy-all, Clear, and a
  "Hide SysEx bytes" toggle.
- **Demo mode** — a complete virtual MicroBrute (firmware 1.0.3.2) that reacts exactly like
  the real device, including reads, writes, and clock settings.
- **Port selector** — detects attached MIDI/SysEx ports; MicroBrute USB ports are highlighted
  and connected automatically at startup when present.
- **Responsive layout** — designed for 1500×940, fits smaller screens with responsive
  columns, a maximize/restore button, fixed header and status bar, and a vertically
  scrollable main content area.

## Requirements

Ubuntu 22.04 / 24.04 (or any modern Linux distribution) with:

- A C++17 compiler (GCC 11+ or Clang 14+)
- CMake 3.16+ and Ninja or Make
- `pkg-config`
- **SDL2** (`libsdl2-dev`)
- **ALSA** (`libasound2-dev`) — used for the ALSA sequencer SysEx transport and the preview synth
- **PipeWire** (`libpipewire-0.3-dev`, optional) — enables the native PipeWire MIDI backend
  (`--pipewire`); without it the app still builds and runs with ALSA
- Fonts are bundled in `assets/fonts/`; Dear ImGui v1.91.9b is vendored in `third_party/imgui/`.

```bash
sudo apt install build-essential cmake ninja-build pkg-config libsdl2-dev libasound2-dev libpipewire-0.3-dev
```

## Build

```bash
cmake -S . -B build -G Ninja
cmake --build build
```

(Plain `cmake -S . -B build && cmake --build build -j` works too.)

Run the tests:

```bash
ctest --test-dir build --output-on-failure
```

The core test suite covers the data model, `.mbseq` parser/serializer, SysEx frame
encode/decode, parameter messages, live MIDI output, engine read/write flows, and the mock
device — 188 checks, no GUI or hardware required.

### Install

```bash
sudo cmake --install build --prefix /usr/local
```

This installs:

| Path | Contents |
| --- | --- |
| `bin/brutality` | Application binary |
| `share/brutality/assets/fonts/` | Bundled fonts and licenses |
| `share/applications/brutality.desktop` | Desktop entry |
| `share/icons/hicolor/scalable/apps/brutality.svg` | Application icon |

The binary locates its fonts relative to its install prefix, so it can be launched from a
desktop menu or any directory. Fonts missing entirely falls back to the ImGui default font.

## Usage

```text
brutality [options] [file.mbseq]

  --open <path>       Open a .mbseq file at startup
  --demo              Use the built-in virtual MicroBrute (no hardware needed)
  --no-auto-connect   Do not connect to a MIDI port automatically at startup
  --pipewire          Use the PipeWire MIDI backend instead of ALSA
  --alsa              Use the ALSA sequencer MIDI backend (default)
  --backend <name>    Select the MIDI backend: alsa or pipewire
  -h, --help          Show help and exit
  -v, --version       Show the version and exit
```

With no options, Brutality looks for a MicroBrute on the ALSA sequencer and connects to it
automatically (reading all 8 sequences). If no MicroBrute is present it falls back to the
virtual demo device so the app is always usable. Use `--demo` to force the virtual device,
`--pipewire` (or `--backend pipewire`) to discover ports through PipeWire instead of ALSA,
or `--no-auto-connect` to start disconnected and pick a port from the top bar. The
environment variable `BTY_MIDI_BACKEND=pipewire` does the same as `--pipewire`.

If a MicroBrute is connected after launch, open the port menu in the top bar (the pill at
the top shows the current port), pick it from the list, and press **Connect**. The bottom
of the port menu also has a clickable **MIDI backend** switch between ALSA and PipeWire.

### Keyboard shortcuts

| Key | Action |
| --- | --- |
| `Space` | Play / pause pattern (preview audio or synth MIDI output) |
| `Esc` | Stop playback / close popup |
| `Left` / `Right` | Select previous / next step |
| `Shift+Left` / `Shift+Right` | Select previous / next sequence |
| `Up` / `Down` | Pitch selected step ±1 semitone (`Shift` = octave) |
| `X` / `Delete` / `Backspace` | Toggle selected step between note and rest |
| `Enter` | Audition selected note |
| `1`–`8` | Select sequence |
| `Ctrl+Z` / `Ctrl+Y` | Undo / redo (`Ctrl+Shift+Z` also redoes) |
| `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` | Open / Save / Save as |
| `Ctrl+R` | Read all sequences and settings from the device |

### Preview audio

The pattern preview and step audition use a small built-in SDL audio synth. If no audio
device is available the transport still runs visually and the status bar shows `NO AUDIO`.
Set `BTY_NO_AUDIO=1` to disable audio entirely.

## `.mbseq` file format

`.mbseq` is a plain-text format: eight optional lines, each `N:` followed by up to 64
space-separated steps, where a step is a decimal MIDI note number (`1`–`126`) or
lowercase `x` for a rest. Missing sequences are empty; lines for sequence numbers outside
1–8 or duplicate numbers are rejected with a line-numbered error. Custom sequence names
are optional and written as comment lines such as `# name 3: Bassline` before the sequence
lines; other `#` comment lines are ignored when parsing.

Example (the demo project's first two sequences):

```text
1: 36 x 48 36 39 x 46 36 43 36 x 41 39 48 x 43
2: 60 63 67 72 75 72 67 63 60 63 67 72 75 72 67 x 55 60 63 67 72 67 63 60 55 60 63 67 72 75 72 x
```

Notes use the C4 = MIDI 60 convention (C2 = 36, matching the MicroBrute's default octave).
A sequence's length is simply the number of steps written on its line. Files are written
with CRLF line endings, matching the format used by the MicroBrute community tools.

## USB / SysEx protocol notes

The device speaks raw MIDI SysEx through the ALSA sequencer (or PipeWire's native MIDI
API when `--pipewire` is selected), not the raw MIDI device. The MicroBrute's manufacturer
ID is `00 20 6B`; frames are:

| Purpose | Frame |
| --- | --- |
| Identity request | `F0 7E 7F 06 01 F7` |
| Identity reply | 17 bytes, `F0 7E dev 06 02 00 20 6B 04 00 02 01 V0 V1 V2 V3 F7`; firmware is bytes 12–15 |
| Get sequence chunk | `F0 00 20 6B 05 01 SN 03 3B slot offset 20 F7` |
| Sequence chunk (reply / set) | `F0 00 20 6B 05 01 SN 23 3A slot offset len data[32] F7` |
| Get parameter | `F0 00 20 6B 05 01 SN 00 (param+1) F7` |
| Parameter reply | `F0 00 20 6B 05 01 SN 01 param value F7` |
| Set parameter | `F0 00 20 6B 05 01 SN 01 param value F7` (no acknowledgement) |

Each sequence is 64 bytes split into two 32-byte chunks (`offset` 0 and 32); `SN` is a
rolling sequence counter low nibble. Parameters:

| Function | Parameter | Values |
| --- | --- | --- |
| Gate length | `0x36` | `1` short, `2` medium, `3` long |
| Step length | `0x38` | `4` = 1/4, `8` = 1/8, `16` = 1/16, `32` = 1/32 |
| Clock sync | `0x3C` | `0` auto, `1` internal, `2` external |

Step bytes are note numbers `1`–`126`, `0x7F` for a rest, and `0x00` marks the end/padding
of a sequence. Sequence slots are 0–7 (displayed as 01–08).

## Troubleshooting

- **No MicroBrute listed in the port menu.** Make sure the synth is powered on and connected
  by USB, and check that the ALSA sequencer sees it:

  ```bash
  aconnect -l
  amidi -l
  ```

  The app talks to ALSA sequencer ports (not `/dev/snd/midi*` directly). If another program
  (a DAW, `amidi`, etc.) holds the device or the port is hidden, close it or pick the
  MicroBrute port explicitly in the top bar.
- **"ALSA sequencer unavailable" / can't connect to any port.** Load the sequencer module:
  `sudo modprobe snd-seq`, and ensure your user can access ALSA (normally via the `audio`
  group and a desktop session).
- **Every read/write fails or times out.** Try another USB port/cable; avoid hubs. Large
  transfers are paced and retried by the MIDI engine. Check the activity log for the exact
  SysEx exchange. If the ALSA sequencer has trouble seeing the synth, try `--pipewire`
  (requires a PipeWire build with `libpipewire-0.3-dev`; the port menu also switches
  backends).
- **No sound from the preview.** The synth uses the default SDL audio device. Verify
  `aplay`/PipeWire/PulseAudio works, or unset `BTY_NO_AUDIO`. Without audio the editor
  and hardware transfer still work normally.
- **Blurry or tiny UI.** The layout is designed for 1500×940 and adapts to smaller
  displays; use the maximize/restore button in the top bar to fill the screen. The
  main content scrolls vertically while the header and status bar stay fixed.

## Project layout

```text
src/
  main.cpp            SDL2 / ImGui bootstrap, CLI, event loop, frame pacing
  app.h, app.cpp      application state, workflows, undo, playback
  app_ui*.cpp         custom-drawn UI: frame, grid, pitch lane, inspector, modals
  ui_shared.h         layout constants and shared drawing helpers
  ui_kit.h/.cpp       palette, fonts, icons, buttons, segmented controls
  sequence.h/.cpp     sequence/project model, note names, .mbseq parser/writer
  protocol.h/.cpp     SysEx frame encoding/decoding and device parameters
  midi_transport.h    transport interface
  alsa_midi.cpp       ALSA sequencer raw SysEx transport with port discovery
  pipewire_midi.cpp   optional native PipeWire MIDI SysEx transport and port discovery
  mock_midi.cpp       virtual MicroBrute used for --demo
  midi_engine.h/.cpp  asynchronous read/write queue, retries, timeouts
  audio_preview.h/.cpp  optional SDL preview synth
  paths.h/.cpp        asset and user-directory lookup
tests/test_core.cpp   headless core test suite
third_party/imgui/    vendored Dear ImGui 1.91.9b (MIT)
assets/fonts/         bundled OFL fonts + licenses
packaging/            desktop entry and SVG icon
docs/                 screenshots
```

## Licenses

- Brutality source code: provided as-is for use with the Arturia MicroBrute.
- Dear ImGui: MIT License (`third_party/imgui/LICENSE.txt`).
- Fonts: Barlow Semi Condensed, IBM Plex Sans, and JetBrains Mono under the SIL Open Font
  License; license texts are in `assets/fonts/`.
- SDL2: zlib license. ALSA: LGPL-2.1.

Brutality is an unofficial tool and is not affiliated with Arturia.
