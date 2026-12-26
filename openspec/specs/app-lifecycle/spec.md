# Application Lifecycle and Packaging Specification

## Purpose

Define command-line handling, application startup and auto-connection behavior, SDL2 and
Dear ImGui bootstrapping, asset lookup, build/install packaging, and headless core tests.

## Requirements

### Requirement: Command-line options
The application SHALL accept `--open <path>` or `--open=<path>` to specify a project file
to open at startup, a positional `file.mbseq` argument as the open file when no `--open`
value is set, `--demo` to force the virtual MicroBrute, `--no-auto-connect` to skip
startup connection, `--pipewire`/`--alsa` and `--backend <alsa|pipewire>` (also
`--backend=...` and `BRUTESEQ_MIDI_BACKEND`) to select the MIDI backend, `-h`/`--help` to
print usage and exit 0, and `-v`/`--version` to print `BruteSeq <version>` and exit 0.
`--open` without a following path or a missing/invalid `--backend` value SHALL print an
error and exit 2, and any unknown option beginning with `-` SHALL print an error with a
`--help` hint and exit 2.

#### Scenario: Help exits successfully
- **WHEN** the program is invoked with `--help`
- **THEN** usage text including options and shortcuts is printed and the exit code is 0

#### Scenario: Missing --open argument fails
- **WHEN** the program is invoked with `--open` as the last argument
- **THEN** an error is written to stderr and the exit code is 2

#### Scenario: Unknown option fails
- **WHEN** the program is invoked with `--bogus`
- **THEN** an error is written to stderr and the exit code is 2

#### Scenario: Version output
- **WHEN** the program is invoked with `--version`
- **THEN** it prints `BruteSeq 1.0.0` and exits 0

### Requirement: Startup port discovery and selection
On construction the application SHALL discover ports for the selected backend (ALSA by
default, or PipeWire with `--pipewire`/`--backend pipewire`) and append the built-in demo
port `demo:virtual`. Port selection SHALL preserve the previously selected port when it
still exists, otherwise prefer the connected port, otherwise the first MicroBrute port,
otherwise the first available port. If a startup file is specified, it SHALL be loaded
before connection logic; a failed load SHALL set an error state rather than aborting
startup.

#### Scenario: Demo port is always available
- **WHEN** the app starts with no ALSA ports available
- **THEN** the port list still contains the virtual MicroBrute demo port

#### Scenario: MicroBrute port is preferred
- **WHEN** ALSA discovery finds a MicroBrute port and other MIDI ports
- **THEN** the MicroBrute port is selected as the default

### Requirement: Automatic connection behavior
When `--no-auto-connect` is not set, the app SHALL connect at startup to the selected
port: with `--demo`, the demo port; otherwise the first MicroBrute port if present, else
the demo port. Auto-connect SHALL be skipped when combined with `--no-auto-connect`.
When a file was successfully opened at startup, the connection SHALL NOT overwrite it
with an automatic device read; otherwise auto-connect SHALL trigger a full read-all after
the handshake succeeds. Connecting SUCCEEDED SHALL show firmware in a toast; disconnected
demo state SHALL reset displayed clock settings to defaults until read.

#### Scenario: No hardware falls back to demo
- **WHEN** the app starts normally without `--no-auto-connect` and no MicroBrute is attached
- **THEN** it connects to the virtual demo device

#### Scenario: --demo forces virtual device
- **WHEN** the app starts with `--demo`
- **THEN** it selects and connects to `demo:virtual`

#### Scenario: Explicit no-auto-connect starts disconnected
- **WHEN** the app starts with `--no-auto-connect`
- **THEN** no connection command is submitted and the user can pick a port manually

#### Scenario: Startup file is not overwritten by device read
- **WHEN** the app starts with `--open song.mbseq`
- **THEN** the file is loaded and no automatic read-all replaces it

### Requirement: SDL2 and ImGui initialization
The application SHALL initialize SDL video/timer, create a resizable high-DPI window sized
to at most 1500×940 and clamped to the usable desktop bounds on smaller displays, enforce a
minimum size of 760×520 (clamped to the initial window size), title it
`BruteSeq - MicroBrute sequence editor`, attach a generated application icon, create an
accelerated vsync renderer with software fallbacks, initialize Dear ImGui with SDL2 and
SDL_Renderer2 backends, and load custom fonts with a fallback to ImGui's default font when
custom fonts cannot be loaded. It SHALL support minimizing without spinning, render a frame
loop with frame pacing, process SDL quit, window close, and file-drop events, and shut down
ImGui/SDL resources cleanly on exit.

#### Scenario: Renderer falls back to software
- **WHEN** an accelerated SDL renderer cannot be created
- **THEN** the app attempts a software renderer and continues if one succeeds

#### Scenario: Missing custom fonts still start
- **WHEN** bundled font files cannot be found
- **THEN** the app uses the ImGui default font and remains usable

### Requirement: Asset and user path resolution
The system SHALL resolve `$HOME` as the home directory, falling back to the current
working directory when unset. Asset lookup SHALL search in order: executable directory
`assets/`, executable directory `../share/bruteseq/assets/`, executable directory
`../share/bruteseq/`, the compiled source assets directory, and the current working
directory `assets/`. It SHALL return the absolute path of the first existing regular file
or an empty string when not found.

#### Scenario: Installed asset lookup
- **WHEN** the binary is installed under `/usr/local/bin` and fonts are under `/usr/local/share/bruteseq/assets/fonts`
- **THEN** asset lookup finds the font relative to the install prefix

#### Scenario: Missing asset returns empty string
- **WHEN** an asset name does not exist in any search location
- **THEN** lookup returns an empty string

### Requirement: Build, install, and test packaging
The CMake project SHALL define version 1.0.0, require C++17, locate SDL2, ALSA, and
Threads via pkg-config/CMake, optionally locate `libpipewire-0.3` (defining
`BRUTESEQ_HAVE_PIPEWIRE` when available) and otherwise build the graceful PipeWire stub,
build vendored ImGui, the `bruteseq_core` static library,
the `bruteseq` executable, and (when `BRUTESEQ_BUILD_TESTS` is ON) the headless
`bruteseq_tests` executable registered with CTest as test `core`. The build SHALL copy
`assets/` next to the build-tree binary. Installation SHALL place the binary in `bin/`,
assets in `share/bruteseq/assets/`, the desktop entry in `share/applications/`, and the
SVG icon in `share/icons/hicolor/scalable/apps/`.

#### Scenario: Headless test suite passes
- **WHEN** `ctest --test-dir build --output-on-failure` is run after building
- **THEN** the `core` test executes `bruteseq_tests` without GUI or hardware and reports success

#### Scenario: Install layout
- **WHEN** `cmake --install build --prefix /usr/local` is run
- **THEN** `/usr/local/bin/bruteseq`, the bundled fonts, `bruteseq.desktop`, and `bruteseq.svg` are installed at the documented paths
