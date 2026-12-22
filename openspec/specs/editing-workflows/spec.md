# Editing Workflows Specification

## Purpose

Define editor state transitions and user workflows: selection, editing semantics,
undo/redo, dirty tracking, confirmation flows, keyboard shortcuts, and optimistic clock
setting updates.

## Requirements

### Requirement: Selection model
The system SHALL maintain a selected sequence index (0–7) and selected step index.
Selecting a sequence SHALL stop playback when switching sequences and SHALL clamp the
selected step to 0 for an empty sequence or to length − 1 when it exceeds the new length.
Selecting a step SHALL clamp to 0–length − 1, or to 0 for an empty sequence. Selecting a
sequence SHALL be a no-op for out-of-range indexes.

#### Scenario: Selecting a shorter sequence clamps the step
- **WHEN** step 10 is selected and the user selects a sequence of length 4
- **THEN** the selected step becomes 3

#### Scenario: Selecting an empty sequence resets the step
- **WHEN** the user selects an empty sequence
- **THEN** the selected step becomes 0

### Requirement: Busy-state editing lock
The system SHALL allow editing only when no device operation is pending. While an
operation is pending, edit controls, undo/redo, transforms, file actions, and clock
changes SHALL be rejected or disabled, and the top-level action buttons SHALL not start
additional operations. Editing action functions SHALL return without changing state when
editing is blocked.

#### Scenario: Edit is ignored while busy
- **WHEN** a read or write operation is pending and a note edit is attempted
- **THEN** the project data does not change

### Requirement: Step editing semantics
The system SHALL edit notes and rests through the selected sequence and track a per-slot
last-used note, defaulting to the first note in the sequence or MIDI 60. Writing a valid
note (1–126) at a step SHALL set the note, select the slot and step, update last-used
note, and mark the sequence and document dirty. Writing a rest SHALL set the rest and
mark dirty. Writing the same value that is already present SHALL be a no-op (but still
update selection/last-note as applicable). Toggling a step SHALL turn a rest into the
last-used note and a note into a rest; toggling an inactive step SHALL extend the
sequence with a rest at that step. Adjusting a selected note by a delta SHALL clamp to
1–126 and SHALL convert a selected rest to the last-used note instead. Adjusting does
nothing for an invalid step or a step outside the current length.

#### Scenario: Toggle rest uses last note
- **WHEN** the last used note for the slot was 64 and a selected rest is toggled
- **THEN** the step becomes note 64

#### Scenario: Adjusting a rest inserts the last note
- **WHEN** the selected step is a rest and the user presses an upward pitch key
- **THEN** the step becomes a note at the last-used pitch

#### Scenario: Same-value edit does not push undo
- **WHEN** a note write sets the same note already present at an active step
- **THEN** no undo snapshot is added

### Requirement: Sequence-level edits
The system SHALL support setting the selected sequence length (clamped 0–64), transposing
all notes by a delta, reversing, rotating left, and clearing. These actions SHALL push an
undo snapshot only when they change the sequence: length changes that differ, non-empty
transpositions that fit within range, Reverse/Rotate only for length greater than one,
and Clear only for non-empty sequences. Successful changes SHALL mark the sequence as
modified and update last-used note for transposition when valid. Clearing or shortening
below the playhead SHALL stop playback when the playing slot is affected. Invalid
transpositions SHALL leave the sequence unchanged and show a toast.

#### Scenario: No-op extent change is ignored
- **WHEN** the sequence length is already 16 and length 16 is requested
- **THEN** no undo entry is added and nothing is marked modified

#### Scenario: Shortening stops playback past new length
- **WHEN** the playing sequence is shortened so the playhead is beyond the new length
- **THEN** playback stops

### Requirement: Undo and redo history
The system SHALL maintain a linear undo stack of up to 80 snapshots, each capturing the
full project, per-sequence unsent-to-device flags, and document dirty flag. Any new edit
SHALL push the current snapshot and clear the redo stack. Undo SHALL push the current
state onto the redo stack and restore the last undo snapshot; redo SHALL push the current
state onto the undo stack and restore the last redo snapshot. Undo and redo SHALL be
disabled while busy or when the corresponding stack is empty, SHALL stop playback when
restoring a different state, SHALL clamp selection to the restored sequence, and SHALL
set status text to `Undo` or `Redo`. Device reads and file loads SHALL clear both stacks.
The history SHALL drop the oldest snapshot when exceeding 80 entries.

#### Scenario: Undo restores edited step
- **WHEN** an edit changes a note and undo is performed
- **THEN** the previous project, modified flags, and dirty flag are restored

#### Scenario: New edit clears redo history
- **WHEN** the user undoes and then makes a new edit
- **THEN** the redo stack becomes empty

#### Scenario: History retains at most 80 states
- **WHEN** more than 80 edits are recorded
- **THEN** only the most recent 80 undo snapshots remain available

### Requirement: Dirty tracking and unsaved confirmations
The system SHALL mark the edited sequence as unsent-to-device and mark the project
document dirty on any edit. Connecting with an unsent-changes check SHALL only auto-read
when the document has no unsaved changes. Reading from the device SHALL prompt for
confirmation when the document is dirty or any sequence has unsent changes, and otherwise
read immediately. Opening a file (dialog or drag-and-drop) SHALL prompt when the document
is dirty. Quitting SHALL prompt when the document is dirty. Each prompt SHALL offer
Cancel and a destructive confirm action; canceling SHALL leave state unchanged. Successful
read-all, successful file load, and successful save SHALL clear the appropriate dirty
state; successful writes clear the modified flag for each written slot.

#### Scenario: Read over dirty edits asks first
- **WHEN** the project has unsaved edits and read-all is requested
- **THEN** a confirmation dialog appears before any device read is enqueued

#### Scenario: Confirm read replaces editor contents
- **WHEN** the user confirms the read-all prompt and the device read succeeds
- **THEN** the project is replaced with device sequences, unsent flags are cleared, dirty state is false, and undo history is cleared

#### Scenario: Quit with dirty project prompts
- **WHEN** the project has unsaved changes and quit is requested
- **THEN** the app asks for confirmation before exiting

#### Scenario: Saving clears dirty state
- **WHEN** a save succeeds
- **THEN** the document dirty flag is cleared and the current path is updated

### Requirement: Optimistic clock setting updates
When the user changes a clock setting while connected, the system SHALL record the
previous settings, apply the new valid value immediately to the displayed settings, mark
settings known, and enqueue a `WriteSetting` command. A no-op change to the same value
SHALL do nothing. If the write fails, the system SHALL restore the previous settings and
clear the pending setting undo; success clears the pending undo. Requiring a connection
SHALL show an informational toast when disconnected.

#### Scenario: Failed setting write rolls back display
- **WHEN** a clock setting write fails
- **THEN** the displayed clock settings revert to their prior values

#### Scenario: Setting change while disconnected does nothing
- **WHEN** the user attempts to change a clock setting with no device connected
- **THEN** settings are unchanged and an informational toast is shown

### Requirement: Keyboard shortcuts
The system SHALL implement keyboard shortcuts when no modal is open: `Ctrl+Z` undo,
`Ctrl+Shift+Z` or `Ctrl+Y` redo, `Ctrl+O` open, `Ctrl+S` save, `Ctrl+Shift+S` save as,
`Ctrl+R` read all, `Space` play/pause preview, `Esc` stop playback, `Enter` or keypad
Enter audition selected note, Left/Right select previous/next step, `Shift+Left/Right`
select previous/next sequence with wraparound, Up/Down adjust selected note ±1 semitone
(`Shift` = ±12 semitones), `X`, `Delete`, or `Backspace` toggle selected step between note
and rest, and `1`–`8` select sequence. Non-modifier editing shortcuts SHALL be ignored
while a text input wants keyboard input; all shortcuts SHALL be ignored while a modal is
open.

#### Scenario: Shift-arrow wraps sequences
- **WHEN** sequence 8 is selected and Shift+Right is pressed
- **THEN** sequence 1 is selected

#### Scenario: Up/down adjusts pitch
- **WHEN** a note step is selected and Up is pressed with Shift held
- **THEN** the note rises by 12 semitones, clamped to the legal MIDI range

#### Scenario: Digits select sequences
- **WHEN** the user presses key `3` outside a text input
- **THEN** sequence 3 is selected

#### Scenario: Modals suppress shortcuts
- **WHEN** a modal dialog is open
- **THEN** keyboard shortcuts do not modify the project or trigger file/device actions

### Requirement: File and modal dismissal behavior
The system SHALL dismiss confirmation dialogs and file/log dialogs with Escape or their
Cancel/Close controls without applying the pending action. File drops SHALL be queued and
processed when the app is not busy and no modal is open.

#### Scenario: Escape closes log dialog
- **WHEN** the activity log modal is open and Escape is pressed
- **THEN** the modal closes and editing shortcuts resume
