# Editor UI Specification

## Purpose

Define the main application layout and its visual/editor components: top bar, sequence
sidebar, step grid, pitch lane, inspector, clock settings, footer, toasts, activity log,
and modal surfaces.

## Requirements

### Requirement: Main frame and responsive layout
The system SHALL render a single window with fixed header (top bar) and footer (status
bar) regions surrounding a vertically scrollable main content region containing a left
sequence sidebar, center editor (sequence header, step grid, pitch lane, transport bar),
and right inspector column. The top bar SHALL include a maximize/restore button that
toggles the SDL window between maximized and restored states. The window SHALL open at
up to 1500×940, clamped to fit the usable desktop area, enforce a minimum size of
760×520 (clamped to the initial window size), and size its three columns responsively so
the interface fits the horizontal width without horizontal scrolling. The main content
region SHALL always provide a vertical scroll bar and expand pane heights to a natural
minimum so shorter screens scroll vertically while header and footer stay fixed. The step
grid SHALL use 16 columns normally and 8 columns when the center pane is narrow, and modal
popups SHALL be centered over a dimmed background.

#### Scenario: Window has minimum size enforcement
- **WHEN** the application window is created
- **THEN** its initial size is clamped to the desktop usable bounds (up to 1500×940) and resizing below 760×520 is prevented unless the initial window is smaller

#### Scenario: Window has minimum size enforcement
- **WHEN** the application window is loaded
- **THEN** the window is maximized to fullscreen mode

#### Scenario: Columns fit the screen width
- **WHEN** the window is narrowed to a smaller display width
- **THEN** the sidebar, center editor, and inspector columns shrink proportionally to remain within the viewport width

#### Scenario: Content scrolls vertically on short screens
- **WHEN** the window height is too small for the natural content height
- **THEN** the fixed header and footer remain visible while the main content region scrolls vertically using its scroll bar

#### Scenario: Maximize button toggles window state
- **WHEN** the user clicks the maximize button in the top bar
- **THEN** the SDL window maximizes, the button shows a restore icon, and a second click restores the window

#### Scenario: Grid reflows when narrow
- **WHEN** the center editor width falls below 580 pixels
- **THEN** the 64-step grid switches from 16 columns to 8 columns

#### Scenario: Side containers are draggable
- **WHEN** the user drags the vertical grip between the left container and the center editor, or between the center editor and the right container
- **THEN** the corresponding side container resizes horizontally, clamped so the center editor retains its minimum width, and the layout reflows responsively

#### Scenario: Side container widths reset
- **WHEN** the user double-clicks a side-container resize grip
- **THEN** that side container returns to its automatic responsive width

### Requirement: Top bar controls and device pill
The menu bar SHALL show the application icon at its left edge, before the menus. The top bar below it SHALL
show a device selector/connection pill, Connect or Disconnect button, Read button, Send
button with a modified-sequence count badge, an Activity log button, and a maximize/restore
window button. When disconnected, the device selector SHALL list discovered ports
with DEMO/MICROBRUTE badges, refresh ports when opened, and let the user select a port.
When connected, the pill SHALL show the connected label, firmware version, and a
`Demo device` indicator for the virtual device. Connect SHALL be disabled while busy or
when no port is selected; Read, Send, and read/send controls SHALL be disabled while
disconnected or busy. The Send tooltip SHALL indicate whether modified sequences or the
selected sequence will be sent.

#### Scenario: Connected pill shows firmware
- **WHEN** the app is connected to the virtual device
- **THEN** the top bar pill displays the connected port label, firmware `1.0.3.2`, and `Demo device`

#### Scenario: Controls gate on connection
- **WHEN** no device is connected
- **THEN** the Read and Send buttons are disabled and the Connect button is available for the selected port

#### Scenario: Modified badge tracks unsent sequences
- **WHEN** one or more sequences have edits not yet written to the device
- **THEN** the Send button shows a badge with the number of modified sequences

### Requirement: Sequence sidebar
The sidebar SHALL display all eight sequences inside one single Sequences container,
showing rows with the 1-based sequence number, editable sequence name, either `Empty` or
step and note counts, a miniature pitch preview of the pattern, and a modified indicator
when edits have not been sent to the device. Clicking a row SHALL select that sequence.
Double-clicking a row name or using the rename button in the center sequence header SHALL
start inline name editing; committing a name SHALL mark the project dirty and be undoable.
The sidebar SHALL also show a Project File container with untitled/current filename, path,
`SAVED`/`UNSAVED` state, Open and Save as buttons, and a Shortcuts container.

#### Scenario: Selecting a sequence from the sidebar
- **WHEN** the user clicks the row for Sequence 03
- **THEN** sequence 3 becomes the active sequence and its details fill the center editor

#### Scenario: Modified sequences are marked
- **WHEN** a sequence has unsent edits
- **THEN** its sidebar row and the center header show a modified indicator

#### Scenario: Sequence names are editable
- **WHEN** the user double-clicks a sequence name and enters `Bassline`
- **THEN** the row and center header show `Bassline`, the project becomes dirty, and the name is saved in the `.mbseq` file

### Requirement: Minimizable containers
Every main panel container SHALL provide a minimize/expand chevron in its header. When
minimized, a container SHALL collapse to a compact title bar (40 px) that hides its body
content while preserving its state and controls when expanded. This SHALL apply to the
Sequences, Project File, and Shortcuts containers, the center Sequence Header, Step Grid,
Pitch Lane, and Transport containers, and the Inspector, Sequence Tools, and Clock
Settings containers. Collapsing the step grid, sequence header, or transport SHALL let the
expanded pitch lane grow into the freed vertical space.

#### Scenario: Minimizing a container hides its body
- **WHEN** the user clicks the minimize chevron on the Step Grid container
- **THEN** the Step Grid collapses to a compact title bar and the pitch lane expands

#### Scenario: Expanding restores the container
- **WHEN** the user clicks the chevron on a minimized container
- **THEN** the container expands with its previous contents and state intact

### Requirement: Dockable containers and persisted layout
The system SHALL provide a dotted drag grip in every container header. Dragging a grip
over another container SHALL show a horizontal docking indicator above or below the
target container (based on whether the pointer is in the top or bottom half) and on drop
SHALL insert the dragged container at that position, shifting intervening containers.
Side containers (Sequences, Project File, Shortcuts, Inspector, Sequence Tools, Clock
Settings) SHALL dock vertically within a column or across the left and right columns, with
at least one container remaining in each side column. Center containers (Sequence Header,
Step Grid, Pitch Lane, Transport) SHALL dock vertically only and SHALL reject drops from
side containers (and side containers SHALL reject drops from center containers). A
floating dock label SHALL follow the pointer. The layout configuration (left, right, and
center container order, minimized containers, and side pane widths) SHALL be persisted in
the hidden plain-text file `~/.brutality-layout` in the user's home directory and restored
on startup, falling back to defaults when missing or invalid.

#### Scenario: Side containers dock across columns
- **WHEN** the user drags the Sequences grip and drops it below the Inspector container
- **THEN** Sequences is inserted after Inspector, even across the left and right columns

#### Scenario: Center containers dock vertically
- **WHEN** the user drags the Step Grid grip and drops it above the Pitch Lane container
- **THEN** the Step Grid is inserted immediately before Pitch Lane in the center column

#### Scenario: Center and side containers do not mix
- **WHEN** the user drags a side container grip over a center container, or a center container grip over a side container
- **THEN** no docking target is shown and no move occurs

#### Scenario: Layout persists across restarts
- **WHEN** the user docks containers, minimizes containers, or resizes side panes and restarts the application
- **THEN** the saved container order, minimized states, and side widths are restored from `~/.brutality-layout`

### Requirement: Step grid
The center editor SHALL display 64 step tiles across four 16-step rows (or eight 8-step
rows when narrow), showing the 1-based step number and either a note name or a rest icon
for active steps, while steps outside the current length appear inactive. Clicking an
active step SHALL select it; clicking an inactive step SHALL extend the sequence with
rests up to that step and select it. Double-clicking an active step SHALL toggle between
note and rest. The grid SHALL include an 8/16/32/64 length segmented control, a selected
step highlight and halo, a playing-step highlight during playback, and hover tooltips
reporting step number, note name/MIDI number, or rest/outside-sequence state.

#### Scenario: Clicking outside the sequence extends it
- **WHEN** the user clicks step 20 on a 16-step sequence
- **THEN** the sequence length becomes 20 with steps 16–19 as rests and step 20 selected

#### Scenario: Double-click toggles note and rest
- **WHEN** the user double-clicks an active note tile
- **THEN** that step becomes a rest and a second double-click restores a note using the last used pitch

#### Scenario: Playing step is highlighted
- **WHEN** playback is active on the displayed sequence
- **THEN** the tile at the playhead step is outlined as playing

### Requirement: Pitch lane
The center editor SHALL render a piano-roll style pitch lane for the selected sequence
with pitch rows automatically covering the sequence's notes plus margin (minimum range
24 semitones, clamped to MIDI 12–114), octave labels, beat markers, selected-step
column, inactive shading beyond sequence length, notes as colored bars, rests as markers,
and a playhead column during playback. Pressing and dragging inside the lane over active
steps SHALL draw notes at the hovered pitch and step, recording a single undo entry per
drag gesture. Editing SHALL only apply to steps inside the current sequence length.

#### Scenario: Clicking in the pitch lane draws a note
- **WHEN** the user clicks on a valid pitch row within an active step column
- **THEN** that step is set to the note for that row and selected

#### Scenario: The lane does not extend the sequence
- **WHEN** the user clicks in the shaded region beyond the sequence length
- **THEN** no step is written

#### Scenario: Drag produces one undo entry
- **WHEN** the user drags across several steps and pitches and then undoes
- **THEN** the entire drag is reverted in one undo operation

### Requirement: Step inspector
The inspector SHALL display the selected step number and sequence length, or `NO STEPS`
for an empty sequence, and a card showing `Empty`, `Rest`, or the note name and MIDI
number. It SHALL provide four pitch steppers (−12, −1, +1, +12 semitones), a NOTE/REST
segmented switch, and an Audition note button. Controls SHALL be disabled when editing is
blocked or no valid step is selected, and Audition SHALL require a selected note and
available audio.

#### Scenario: Inspector reflects selected note
- **WHEN** step 2 of sequence 1 holds MIDI note 48
- **THEN** the inspector displays `C3`, `MIDI 48`, and the step count position

#### Scenario: Pitch stepper adjusts selected step
- **WHEN** the user presses the `+1` stepper on a selected note
- **THEN** the selected note rises by one semitone (clamped to 1–126) and is marked modified

### Requirement: MIDI input step entry
The inspector SHALL provide a MIDI In toggle that arms step entry from the connected
MicroBrute's USB/MIDI keyboard input. It SHALL be available only when a real MicroBrute is
connected and no operation is busy, SHALL be disarmed on disconnect, and SHALL explain why
it is unavailable for the virtual demo device or disconnected state. While armed, each
incoming Note On message (channel 1–16, velocity > 0; Note On with velocity 0 is treated
as Note Off and ignored) SHALL clamp its pitch to the legal 1–126 sequence range, write
that note to the currently selected step with a new undo entry, and advance the step
cursor to the next step. Writing beyond the current sequence length SHALL extend the
sequence, and the advanced cursor beyond the end SHALL be visible as a selected next-step
tile. Non-Note-On messages and incoming MIDI while busy or while a modal is open SHALL be
ignored.

#### Scenario: Playing a note fills the selected step
- **WHEN** MIDI In is armed, step 3 is selected, and note C4 is played on the MicroBrute
- **THEN** step 3 becomes MIDI note 60 and the selection advances to step 4

#### Scenario: Playing notes extends an empty sequence
- **WHEN** MIDI In is armed on an empty sequence and C4 then E4 are played
- **THEN** the sequence contains C4 at step 1 and E4 at step 2 with the next-step cursor at step 3

#### Scenario: MIDI input is disarmed on disconnect
- **WHEN** MIDI In is armed and the user disconnects from the MicroBrute
- **THEN** MIDI In turns off and later incoming notes do not edit the sequence

### Requirement: QWERTY keyboard step entry
The inspector SHALL provide a **Keys In** toggle that arms step entry from the computer
keyboard. When armed, the piano-style layout `A W S E D F T G Y H U J K O L P ;` SHALL map
to semitones 0 through 16 above the current keyboard octave base (default C4 = MIDI 60),
clamped to the legal 1–126 range. Each mapped key press SHALL write the note to the
selected step with a new undo entry and advance the step cursor, extending the sequence
when past its end. `[` and `]` SHALL shift the keyboard base down/up by an octave within a
bounded range. Keyboard note input SHALL be ignored while a text field is active, while a
modal is open, while renaming a sequence, while a MIDI operation is busy, or when Ctrl, Alt,
or Super is held; existing non-modifier shortcuts SHALL continue to work.

#### Scenario: QWERTY key fills the selected step
- **WHEN** Keys In is armed at the default C4 octave, step 1 is selected, and `A` is pressed
- **THEN** step 1 becomes MIDI note 60 and the selection advances to step 2

#### Scenario: QWERTY octave shifts
- **WHEN** Keys In is armed and the user presses `]` then `A`
- **THEN** the keyboard base moves to C5 and the note written is MIDI 72

#### Scenario: Typing in a text field is not captured
- **WHEN** Keys In is armed and a sequence rename text field is active
- **THEN** typing letters edits the name rather than writing sequence notes

### Requirement: Sequence tools
The inspector SHALL provide sequence-level tools: length 8/16/32/64 segmented control,
transpose-all buttons (−12, −1, +1, +12), Reverse, Rotate (left), and Clear sequence.
All tools SHALL be disabled while editing is blocked; transpose requires a non-empty
sequence, Reverse/Rotate require length greater than one, and Clear requires a non-empty
sequence and shows a toast mentioning Ctrl+Z after clearing.

#### Scenario: Transpose-all refuses out-of-range shifts
- **WHEN** transposing a sequence would move a note outside 1–126
- **THEN** the transform is rejected and a toast explains the MIDI range limit

#### Scenario: Clear shows undo hint
- **WHEN** the user clears a non-empty sequence
- **THEN** the sequence becomes empty and a toast reports that it can be undone with Ctrl+Z

### Requirement: Clock settings strip
The inspector SHALL show a Clock Settings panel with step length (1/4, 1/8, 1/16, 1/32),
gate length (SHORT, MEDIUM, LONG), and clock sync (AUTO, INTERNAL, EXTERNAL) segmented
controls, plus a DEVICE/PREVIEW tag and explanatory note. Clock controls SHALL be enabled
only when a device is connected and editing is not busy. Changing a value SHALL attempt
to write it to the device immediately and update the displayed value optimistically.

#### Scenario: Disconnected clock controls are preview-only
- **WHEN** no device is connected
- **THEN** the panel shows the PREVIEW tag and clock controls are disabled

#### Scenario: Connected clock change is sent immediately
- **WHEN** a connected user selects `1/32` for step length
- **THEN** a write-setting command is enqueued for parameter `0x38` with value 32

### Requirement: Footer, status, progress, and toasts
The footer SHALL show a status dot and message, a `DEMO DEVICE` pill when connected to
the demo transport, Brutality version, a clickable latest activity-log snippet, and an
operation progress area with label, progress bar, and Cancel button while an operation
is active. Status SHALL visually distinguish errors, connected state, and busy activity.
Toasts SHALL display up to 5 transient messages styled by severity, remain above panes
and popups, and expire after their configured duration (default 3400 ms).

#### Scenario: Error status is shown in red
- **WHEN** a connection or operation fails
- **THEN** the footer status message reflects the failure with error styling and a toast is shown

#### Scenario: Progress exposes cancel
- **WHEN** a long-running device operation is in progress
- **THEN** the footer shows its label and progress bar plus a Cancel button that requests cancellation

### Requirement: Activity log modal
The activity log modal SHALL list timestamped session entries with a colored level tag
(`INFO`, `TX`, `RX`, `ERR`) and message, auto-scroll to the newest entry, and show an
empty-state hint when nothing is visible. Its toolbar SHALL provide toggling `Hide SysEx
bytes` (hiding TX/RX entries whose text begins with `F0` from the list, copy, and footer
snippet), `Copy all` (copying all visible entries as `[time] TAG  text` lines to the
clipboard), and `Clear`, plus a visible entry count. The footer activity snippet SHALL
show the most recent visible log line and clicking it SHALL open the log modal. The
session SHALL retain at most 4000 log entries, dropping the oldest.

#### Scenario: Hide SysEx filters raw traffic
- **WHEN** the user enables Hide SysEx bytes
- **THEN** TX/RX hex frames beginning with `F0` disappear from the list and copied output while Info/Error lines remain

#### Scenario: Copy all copies formatted visible entries
- **WHEN** the user presses Copy all
- **THEN** the clipboard contains the formatted visible log lines and a confirmation toast appears

#### Scenario: Log is capped
- **WHEN** more than 4000 log entries are appended in a session
- **THEN** the oldest entries are discarded to keep no more than 4000

### Requirement: Modal dialogs and popups
The system SHALL render modal dialogs for confirmations, file open/save, and the activity
log with rounded panels, close controls, keyboard Escape dismissal where specified, and
blocking behavior for background shortcuts. Confirmation dialogs SHALL show a title, body,
Cancel button, and a confirm button styled as dangerous for destructive actions. The file
dialog SHALL show an Open or Save title depending on mode.

#### Scenario: Escape cancels a confirmation
- **WHEN** a confirmation dialog is open and the user presses Escape
- **THEN** the dialog closes without performing the action
