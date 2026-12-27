# Sequence Model Specification

## Purpose

Define the in-memory representation of Brutality projects, sequences, and device clock
settings, including pitch naming, editing helpers, statistics, and pattern transforms.

## Requirements

### Requirement: Project and sequence representation
The system SHALL represent a project as exactly eight sequences, where each sequence
contains up to 64 steps, a length from 0 to 64, and an optional editor-only name. Each
step SHALL hold either a MIDI note in the range 1–126 or a rest marker (`0x7F`), and a
newly constructed sequence SHALL be empty with length 0, an empty name, and all steps
initialized to rest. Accessing a step outside the 0–63 range SHALL return the rest marker.
Default display labels SHALL be `Sequence 01` through `Sequence 08` when no custom name is
set, and custom non-empty names SHALL replace the default label.

#### Scenario: New sequence is empty
- **WHEN** a `Sequence` is default-constructed
- **THEN** its length is 0 and it is reported as empty

#### Scenario: Out-of-range access is a rest
- **WHEN** code reads step -1 or step 64 from a sequence
- **THEN** the sequence reports a rest rather than reading invalid memory

### Requirement: Pitch naming
The system SHALL provide pitch-class names and note names using the C4 = MIDI 60
convention. `noteName` SHALL return the pitch class followed by the octave (for example
MIDI 60 → `C4`, MIDI 36 → `C2`, MIDI 126 → `F#9`), SHALL return `--` for values outside
0–127, and `pitchClassName` SHALL return `-` for negative values.

#### Scenario: Note names follow C4 = 60
- **WHEN** MIDI note 60, 61, 69, 36, or 126 is converted to a note name
- **THEN** the results are `C4`, `C#4`, `A4`, `C2`, and `F#9` respectively

#### Scenario: Invalid note values are handled
- **WHEN** a negative MIDI value is passed to `pitchClassName` or a value above 127 is
  passed to `noteName`
- **THEN** the helper returns `-` or `--` respectively

### Requirement: Step editing extends the sequence
The system SHALL allow setting a note or rest at any step from 0 to 63. Writing at or
beyond the current length SHALL fill skipped positions with rests and extend the length
to include the written step. `setNote` SHALL clamp notes to 1–126, and passing the rest
marker or empty marker (`0x00`) SHALL be treated as writing a rest. `setNote` and
`setRest` SHALL ignore out-of-range steps.

#### Scenario: Writing past the end extends with rests
- **WHEN** note 60 is written to step 4 of an empty sequence
- **THEN** the sequence length becomes 5, steps 0–3 are rests, and step 4 is a note

#### Scenario: Note values are constrained
- **WHEN** a note value of 200 is written to step 0
- **THEN** the stored note is clamped to 126

#### Scenario: Rest and empty markers write a rest
- **WHEN** `setNote` is called with 127 or 0 at step 2
- **THEN** step 2 is stored as a rest

### Requirement: Length changes and clearing
The system SHALL clamp sequence length to 0–64. Shortening a sequence SHALL erase the
steps beyond the new length so regrowing the sequence does not resurrect previous data;
extending SHALL fill new positions with rests. Clearing a sequence SHALL reset all steps
to rest and set length to 0.

#### Scenario: Truncated steps do not return
- **WHEN** a sequence is shortened and then lengthened again
- **THEN** the truncated steps are rests when the sequence regrows

#### Scenario: Clearing empties the sequence
- **WHEN** `clear` is called on a populated sequence
- **THEN** length becomes 0 and all steps are rests

### Requirement: Sequence statistics
The system SHALL report the number of notes, number of rests, and optional lowest and
highest sounding notes within the sequence's active length. Rests SHALL be counted for
steps from 0 to length − 1 that are not notes. Lowest and highest note queries SHALL
return no value when the sequence contains no notes.

#### Scenario: Notes and rests are counted
- **WHEN** a length-5 sequence has one note at step 4 and rests elsewhere
- **THEN** note count is 1, rest count is 4, lowest note is 60, and highest note is 60

#### Scenario: Empty sequence has no pitch bounds
- **WHEN** lowest or highest note is queried on a sequence with no notes
- **THEN** the result is empty

### Requirement: Atomic transposition
The system SHALL transpose every sounding note in a sequence by a semitone delta while
leaving rests unchanged. If any note would move outside the legal 1–126 range, the
transposition SHALL fail, return false, and leave the sequence completely unchanged.

#### Scenario: Transposition is rejected when out of range
- **WHEN** a sequence contains note 126 and transposition by +1 is requested
- **THEN** the operation returns false and the sequence is unchanged

#### Scenario: Valid transposition shifts all notes
- **WHEN** a sequence is transposed by a delta that keeps every note in 1–126
- **THEN** every sounding note moves by that delta and rests are unchanged

### Requirement: Reverse and rotate transforms
The system SHALL reverse the order of the active steps and SHALL rotate the active steps
one position to the left (moving the first step to the end). Reverse and rotate SHALL
operate only on the active length and SHALL leave length-0 or length-1 sequences
unchanged.

#### Scenario: Reverse flips active steps
- **WHEN** a 16-step sequence is reversed
- **THEN** the first and last active steps swap positions and step count is unchanged

#### Scenario: Rotate moves the first step to the end
- **WHEN** a sequence with length greater than one is rotated left
- **THEN** step 0 receives the old step 1 and the last active step receives the old step 0

### Requirement: Sequence equality
The system SHALL compare sequences by length and by every step within the active length.
Steps beyond the length and the editor-only name SHALL not affect equality.

#### Scenario: Sequences with different lengths differ
- **WHEN** two sequences hold identical leading notes but different lengths
- **THEN** they compare unequal

### Requirement: Device settings model
The system SHALL model device clock settings with a step length (default 16), gate length
(default 2), sync mode (default 0), and a `known` flag (default false). Settings equality
SHALL compare only step length, gate length, and sync value.

#### Scenario: Default device settings
- **WHEN** `DeviceSettings` is default-constructed
- **THEN** step length is 16, gate length is 2, sync is 0, and known is false

### Requirement: Built-in demo project
The system SHALL provide a deterministic demo project containing eight populated
sequences, with sequence lengths and note/rest content matching the shipped demo patterns
(including sequence 1's 16-step pattern beginning `36 x 48 36` and sequence 2's 32-step
pattern beginning `60 63 67 72`).

#### Scenario: Demo project is deterministic
- **WHEN** the demo project is created twice
- **THEN** both projects contain the same eight sequences, lengths, notes, and rests
