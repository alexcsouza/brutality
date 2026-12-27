# SysEx Protocol Specification

## Purpose

Define the Arturia MicroBrute SysEx frame encoding and decoding used for device identity,
sequence transfers, and global clock parameter access.

## Requirements

### Requirement: Device identity exchange
The system SHALL construct the Universal Non-Real-Time Identity Request as
`F0 7E 7F 06 01 F7`. It SHALL parse an Identity Reply of at least 17 bytes that starts
with `F0 7E`, has subtype bytes `06 02`, contains Arturia manufacturer ID `00 20 6B`,
family bytes `04 00`, and model bytes `02 01`, and terminates with `F7`. Firmware bytes
12–15 SHALL each be `<= 0x7F` and SHALL be formatted as `V0.V1.V2.V3`.

#### Scenario: Identity request bytes
- **WHEN** Brutality requests the device identity
- **THEN** the emitted frame is `F0 7E 7F 06 01 F7`

#### Scenario: Valid identity reply yields firmware version
- **WHEN** an identity reply contains firmware bytes `01 00 03 02`
- **THEN** parsing succeeds and reports `1.0.3.2`

#### Scenario: Wrong model is rejected
- **WHEN** an identity reply has model bytes other than `02 01`
- **THEN** parsing fails even if other fields match

### Requirement: Sequence chunk get request
The system SHALL build a get-sequence request with the Arturia header
`F0 00 20 6B 05 01 SN`, type `03`, subtype `3B`, slot masked to 3 bits, offset byte,
requested chunk size `0x20` (32), and terminator `F7`. The sequence number `SN` SHALL be
the provided rolling counter masked appropriately.

#### Scenario: Request first chunk of slot 2
- **WHEN** a get request is built for slot 2, offset 0, counter 0
- **THEN** the frame is `F0 00 20 6B 05 01 00 03 3B 02 00 20 F7`

#### Scenario: Request second chunk with rolling counter
- **WHEN** a get request is built for slot 6, offset `0x20`, counter `0x17`
- **THEN** the frame is `F0 00 20 6B 05 01 17 03 3B 06 20 20 F7`

### Requirement: Sequence chunk set message
The system SHALL build a 45-byte sequence set/reply message with header
`F0 00 20 6B 05 01 SN`, type `23`, subtype `3A`, slot masked to 3 bits, offset, count,
32 payload bytes, and `F7`. The count SHALL be clamped to 0–32. Payload data SHALL be
masked to 7 bits, with unused payload positions padded with `0x00`.

#### Scenario: Set message has fixed 45-byte length
- **WHEN** a sequence message is built with three steps `36, 127, 48` for slot 1, offset 0
- **THEN** the message length is 45 bytes, the count byte is 3, payload starts `24 7F 30`, and remaining payload bytes are zero

#### Scenario: Counts outside 0–32 are clamped
- **WHEN** a set message is requested with count 40
- **THEN** the emitted count byte is 32

### Requirement: Sequence message parsing
The system SHALL parse sequence replies/echoes only when the frame has a valid Arturia
header with the expected counter, type `23`, subtype `3A`, expected slot, expected offset,
and starts with `F0` and ends with `F7`. Parsing SHALL return the reported count and up to
32 payload bytes, zero-filling missing payload bytes.

#### Scenario: Matching sequence message parses
- **WHEN** a valid message is parsed with matching counter, slot, and offset
- **THEN** parsing succeeds and returns the count and payload data

#### Scenario: Mismatched metadata is rejected
- **WHEN** the counter, slot, or offset differs from the expected value
- **THEN** parsing returns false

### Requirement: Parameter messages
The system SHALL build parameter get requests as
`F0 00 20 6B 05 01 SN 00 (param+1)&0x7F F7`, and parameter set messages as
`F0 00 20 6B 05 01 SN 01 param value&0x7F F7`. It SHALL parse parameter replies matching
the Arturia header, expected counter, type `01`, and expected parameter, returning the
reply value byte. Parameter replies SHALL be accepted in the compact 11-byte hardware
form `F0 00 20 6B 05 01 SN 01 param value F7` as well as padded forms.

#### Scenario: Parameter get encodes shifted parameter byte
- **WHEN** a get request is built for parameter `0x38` with counter `0x05`
- **THEN** the frame is `F0 00 20 6B 05 01 05 00 39 F7`

#### Scenario: Parameter set encodes parameter and value
- **WHEN** a set message is built for parameter `0x38`, value 32, counter `0x06`
- **THEN** the frame is `F0 00 20 6B 05 01 06 01 38 20 F7`

#### Scenario: Parameter reply returns value only for matching parameter
- **WHEN** a valid reply for parameter `0x38` reports value `0x10`
- **THEN** parsing succeeds with value 16, while parsing the same reply expecting `0x36` fails

### Requirement: Protocol constants and hex formatting
The system SHALL expose the parameter codes gate length `0x36`, step length `0x38`, and
clock sync `0x3C`, and SHALL format byte buffers as space-separated uppercase hexadecimal
pairs for diagnostic logs.

#### Scenario: Hex formatting
- **WHEN** the byte sequence `{0xF0, 0x00, 0x0A}` is formatted
- **THEN** the result is `F0 00 0A`
