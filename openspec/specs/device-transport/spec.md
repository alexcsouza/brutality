# Device Transport Specification

## Purpose

Define MIDI port discovery, the ALSA sequencer SysEx transport, transport selection, and
the built-in virtual MicroBrute used for demo mode and tests.

## Requirements

### Requirement: Transport abstraction
The system SHALL define a full-duplex `MidiTransport` interface whose messages include
leading `F0` and trailing `F7` bytes, with operations to open a port by ID, close, check
open state, send SysEx, receive SysEx with a timeout, and report a human-readable
description.

#### Scenario: Demo transport reports open state
- **WHEN** a mock transport is opened with a `demo:` port ID and later closed
- **THEN** `isOpen()` is true after open and false after close

### Requirement: ALSA port discovery
The system SHALL enumerate ALSA sequencer ports that are MIDI-generic, not `NO_EXPORT`,
and support both subscription directions. It SHALL exclude ALSA client 0, the
application's own client, ports with empty names, and ports named `Timer`. Each discovered
port SHALL have ID `alsa:<client>:<port>`, client and port names, and SHALL be marked as
a MicroBrute when the lowercased combined client/port name contains `microbrute` or
`arturia`. Ports SHALL be sorted with MicroBrute ports first, then by client name, client
number, and port number. Failure to open the ALSA sequencer SHALL yield an empty list
rather than crashing.

#### Scenario: MicroBrute ports sort first
- **WHEN** discovery finds a general MIDI port and a port whose client name contains `MicroBrute`
- **THEN** the MicroBrute port appears first and is flagged `isMicroBrute`

#### Scenario: ALSA unavailability is graceful
- **WHEN** the ALSA sequencer cannot be opened
- **THEN** discovery returns no ports

### Requirement: ALSA transport connection and framing
The system SHALL open the ALSA sequencer client `default` in duplex non-blocking mode,
create a port named `BruteSeq` of type `Sequencer`, and subscribe both to and from the
target port. It SHALL reject malformed port IDs and report subscription/open failures as
open errors. Sending SHALL reject payloads smaller than 2 bytes or larger than 4096 bytes,
deliver events directly with the source and destination set, and retry briefly (up to
250 ms) when the kernel reports `EAGAIN`. Receiving SHALL return only queued SysEx
events, ignore other event types, and honor finite or infinite timeouts.

#### Scenario: Invalid ALSA port ID fails to open
- **WHEN** a transport is opened with `invalid:port`
- **THEN** open fails and leaves the transport closed

#### Scenario: Non-SysEx events are ignored
- **WHEN** the sequencer receives clock or active-sensing events alongside SysEx
- **THEN** only SysEx frames are returned by receive calls

### Requirement: Transport selection and demo port
The system SHALL define the demo port ID `demo:virtual` and choose the mock transport for
any port ID beginning with `demo:`, otherwise the ALSA transport. The mock transport
SHALL reject non-demo port IDs and accept any `demo:`-prefixed ID.

#### Scenario: Demo prefix selects virtual device
- **WHEN** a transport is created for `demo:virtual`
- **THEN** the built-in virtual MicroBrute transport is returned

#### Scenario: Mock rejects non-demo open
- **WHEN** the mock transport open is called with `invalid:port`
- **THEN** open fails with an explanatory error

### Requirement: Virtual MicroBrute state and identity
The system SHALL provide an in-process virtual MicroBrute with firmware `1.0.3.2`, the
eight built-in demo patterns, and settings step length 16, gate length 2, sync 0. Its
state SHALL persist across reconnects within one process after first initialization, and
`resetMockDevice` SHALL restore the factory demo project, default settings, and
uninitialized state. The virtual device SHALL reply to Universal Identity Requests with
the expected 17-byte Identity Reply and SHALL simulate replies with roughly 4 ms latency.

#### Scenario: Identity handshake returns firmware
- **WHEN** a connected mock transport receives an identity request
- **THEN** it queues an Identity Reply reporting firmware `1.0.3.2`

#### Scenario: Reset restores demo state
- **WHEN** the mock device is modified and then reset
- **THEN** a subsequent read returns the original demo project and default clock settings

### Requirement: Virtual MicroBrute sequence operations
The virtual device SHALL answer get-sequence requests for offsets 0 and 32 with a
32-byte sequence message containing steps from the stored sequence and zero padding after
the sequence end. On set-sequence messages it SHALL accept only offsets 0 and 32; an
offset-0 write SHALL replace the whole slot so shortened patterns cannot retain stale
steps. Writing SHALL stop at a `0x00` byte, ignore out-of-range slots during reads,
convert invalid step values to rests, and determine sequence length up to the first `0x00`
byte.

#### Scenario: Sequence round-trip through virtual device
- **WHEN** a 64-step sequence is written in two chunks and read back
- **THEN** the read returns the same sequence

#### Scenario: Shortened sequence clears old tail
- **WHEN** a 64-step slot is overwritten with a 32-step sequence
- **THEN** reading the slot back yields length 32 with no stale second-half steps

### Requirement: Virtual MicroBrute parameter operations
The virtual device SHALL answer parameter get requests using the same shifted-parameter
encoding as the real device and SHALL apply parameter set values only when valid:
step length in {4, 8, 16, 32}, gate length in 1–3, and sync in 0–2. Invalid values and
unknown parameters SHALL be ignored. Malformed or foreign SysEx SHALL be ignored without
failing the transport.

#### Scenario: Valid setting is stored
- **WHEN** parameter `0x38` is set to 32 and then requested
- **THEN** the reply reports value 32

#### Scenario: Invalid setting value is ignored
- **WHEN** parameter `0x38` is set to 5
- **THEN** the stored step length remains unchanged

### Requirement: Port labels
The system SHALL produce a label of `Virtual MicroBrute  (Demo)` for the demo port. For
ALSA ports the label SHALL contain the port name (or client name when the port name is
empty), include the client name when not already present, and end with
`(<client>:<port>)`.

#### Scenario: ALSA label includes client and address
- **WHEN** a port has client name `MicroBrute`, port name `MicroBrute MIDI 1`, client 28, port 0
- **THEN** the label includes both names and ends with `(28:0)`
