# MBSEQ File Format Specification

## Purpose

Define the portable `.mbseq` plain-text project format used to load and save all eight
MicroBrute sequences.

## Requirements

### Requirement: Project serialization
The system SHALL serialize a project as exactly eight sequence lines numbered `1:` through
`8:` in ascending order, each terminated by CRLF (`\r\n`). Each active step SHALL be written
as a space-separated decimal MIDI note number or lowercase `x` for a rest, in step order,
with no trailing spaces. Empty sequences SHALL still emit their header line with no steps.
Sequences with a non-empty custom name SHALL emit an optional `# name N: Label` comment
line immediately before their sequence line; unnamed sequences SHALL emit no extra lines.

#### Scenario: Serializing rest and note steps
- **WHEN** sequence 1 contains note 36, rest, note 48
- **THEN** the first output line is `1: 36 x 48\r\n`

#### Scenario: All eight headers are written
- **WHEN** any project is serialized
- **THEN** the output contains eight CRLF-terminated lines and no blank lines between sequence definitions

### Requirement: Flexible project parsing
The system SHALL parse `.mbseq` text accepting CRLF or LF line endings, an optional
UTF-8 BOM, sequence lines in any order, and omitted sequences (treated as empty).
Comment lines beginning with `#` SHALL be ignored except that `# name N: Label` metadata
SHALL assign the custom name for sequence `N` when `N` is 1–8. Continuation lines without
a numeric header SHALL append steps to the current sequence. Rest tokens SHALL include
`x`, `X`, and `-`; decimal `127` SHALL also be treated as a rest. A step token of `0`
SHALL terminate the current sequence so subsequent tokens on that line or in continuation
lines are ignored.

#### Scenario: Out-of-order and wrapped lines parse
- **WHEN** input defines sequence 3 across a header line and a continuation line before defining sequence 1
- **THEN** sequence 3 contains all wrapped steps, sequence 1 contains its steps, and missing sequences are empty

#### Scenario: Zero acts as an end marker
- **WHEN** a sequence line contains `1: 36 38 0 99 99`
- **THEN** sequence 1 has length 2 with notes 36 and 38

#### Scenario: BOM and LF endings are accepted
- **WHEN** input begins with a UTF-8 BOM and uses LF line endings
- **THEN** parsing succeeds

### Requirement: Parser validation and errors
The system SHALL reject malformed input with a descriptive error message and line number
where applicable. The parser SHALL reject missing sequence headers entirely, content before
the first header, sequence numbers outside 1–8, duplicate sequence definitions, more than
64 steps in a sequence, non-numeric/non-rest step tokens, negative numbers, and decimal
notes above 127. Errors for line-level failures SHALL be prefixed with `Line N:`.

#### Scenario: Missing headers are rejected
- **WHEN** input is empty or contains only non-header text
- **THEN** parsing fails and reports that sequence lines are expected

#### Scenario: Duplicate sequence definitions are rejected
- **WHEN** input defines sequence 1 twice
- **THEN** parsing fails with a line-numbered error stating sequence 1 is defined more than once

#### Scenario: Invalid tokens and ranges are rejected
- **WHEN** a line contains `nope`, `-3`, `200`, or sequence header `9:`
- **THEN** parsing fails with a descriptive line-numbered error

#### Scenario: Overlong sequences are rejected
- **WHEN** a sequence line contains more than 64 step tokens
- **THEN** parsing fails with a line-numbered error explaining the 64-step limit

### Requirement: Project file I/O
The system SHALL load `.mbseq` content from a filesystem path in binary mode and SHALL
report a clear error if the file cannot be opened or read. Saving SHALL write the
serialized project in binary mode, truncating any existing destination, flush the stream,
and report an error if the file cannot be opened or written.

#### Scenario: Loading a missing file fails cleanly
- **WHEN** a project is loaded from a path that does not exist
- **THEN** the load returns failure with an error message naming the path

#### Scenario: Saving reports write failures
- **WHEN** a project is saved to an unwritable destination
- **THEN** saving returns false and populates the error string

#### Scenario: Saved projects round-trip
- **WHEN** a project with notes, rests, up to 64 steps, and empty slots is serialized and parsed back
- **THEN** the parsed project equals the original project
