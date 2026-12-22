# MIDI Engine Specification

## Purpose

Define the asynchronous device-operation engine that performs all blocking MIDI/SysEx
I/O on a background worker thread, including connection handshakes, sequence and setting
transfer, retries, cancellation, progress reporting, and diagnostic logging.

## Requirements

### Requirement: Asynchronous worker interface
The system SHALL execute all transport operations on a single background worker thread.
The UI SHALL enqueue `Command` values and receive a monotonically increasing operation
ID; completed `OpResult` values SHALL be retrieved in FIFO order via `pollResult`.
The engine SHALL expose a thread-safe progress snapshot, a cancel-current request, and a
shutdown operation that stops the worker and closes any open transport. Operations SHALL
never block the caller while waiting for USB I/O.

#### Scenario: Command result is polled asynchronously
- **WHEN** a command is enqueued
- **THEN** `enqueue` returns an ID immediately and the completed result can later be popped with `pollResult`

#### Scenario: Shutdown releases the transport
- **WHEN** the engine is shut down while a transport is open
- **THEN** the worker thread joins and the transport is closed

### Requirement: Connection handshake and lifecycle
The system SHALL connect by closing any prior transport, resetting the sequence counter,
creating and opening the transport for the requested port ID, and sending the identity
request. The handshake SHALL allow two attempts with a 900 ms reply timeout per attempt,
accepting a reply only when it is a valid MicroBrute identity reply. On success the
engine SHALL record the firmware version and connection labels and return success. On
failure or cancellation it SHALL close the transport and leave the engine disconnected
with a descriptive error. Disconnect SHALL close the transport, clear connection state,
and succeed. Read, write, and setting operations SHALL fail with a not-connected error
when no connection is open.

#### Scenario: Successful connection reports firmware
- **WHEN** the engine connects to the virtual MicroBrute
- **THEN** the result succeeds, reports firmware `1.0.3.2`, and includes connection logs

#### Scenario: Operations require a connection
- **WHEN** a read-all, write, or setting operation is submitted while disconnected
- **THEN** it fails with a not-connected error

#### Scenario: Bad port fails cleanly
- **WHEN** connection is attempted to an invalid port
- **THEN** the connect operation fails and a subsequent operation still fails as not connected

### Requirement: Read all sequences and settings
When connected, the engine SHALL read all eight sequence slots by requesting 32-byte
chunks at offsets 0 and 32 with rolling 7-bit sequence counters. It SHALL stop reading a
slot's second chunk when the first chunk contains a `0x00` terminator, treat `0x7F` and
invalid bytes as rests, and treat `0x00` as end-of-sequence. If any chunk fails, the
result SHALL fail, return no partial project, and mark all slots unknown; cancellation
SHALL produce a cancelled failure. On success each slot SHALL be marked known, and clock
settings SHALL then be read as an optional bonus: sequences remain valid if any setting
query or validation fails, with `settingsKnown` false. Progress SHALL update as each
sequence is processed.

#### Scenario: Read all returns the full virtual device
- **WHEN** read-all is executed after connecting to the virtual device
- **THEN** all eight slots are known, the project equals the demo project, and settings are known with defaults 16/2/0

#### Scenario: Failed chunk discards partial results
- **WHEN** a sequence chunk request receives no valid reply after retries
- **THEN** the operation fails, no slots are marked known, and the caller's existing buffer is untouched by partial data

#### Scenario: Missing clock settings do not fail sequence read
- **WHEN** all eight sequences are read but clock-setting replies are invalid or absent
- **THEN** read-all still succeeds and reports settings as unknown

### Requirement: Read settings
When connected, the engine SHALL read step length, gate length, and clock sync in that
order, validating each against its legal values. It SHALL fail with a cancelled message
when cancelled and with a descriptive error when any setting is unavailable or invalid.
On success it SHALL return known settings and a success message.

#### Scenario: Settings round-trip
- **WHEN** step length, gate length, and sync are written and read back
- **THEN** the read returns the written values

### Requirement: Write sequences
When connected, the engine SHALL filter slot indexes to 0–7, remove duplicates, and fail
if no valid slots remain. For each slot it SHALL send the first chunk with the first
`min(length, 32)` steps, and when length exceeds 32 SHALL wait about 15 ms and send the
second chunk starting at offset 32 with the remaining steps. Transfers SHALL pace slots
with about 24 ms spacing, record written and failed slots separately, log each outgoing
SysEx message, and stop early on a send failure unless cancelled. The operation SHALL
succeed only when not cancelled, no slot failed, and every requested slot was written;
messages SHALL distinguish single-sequence writes and multi-sequence writes.

#### Scenario: Writing multiple changed slots
- **WHEN** four slots including a 64-step pattern, a 3-step pattern, an empty slot, and a 1-step pattern are written
- **THEN** the result succeeds, lists all four as written, and a subsequent read returns those exact sequences

#### Scenario: Writing only modified slots preserves others
- **WHEN** only slots 0–3 are written
- **THEN** untouched slot 4 retains its previous device contents

#### Scenario: Empty slot list fails
- **WHEN** a write command contains no valid slot indexes
- **THEN** the operation fails with a no-sequences-selected message

### Requirement: Write setting
When connected, the engine SHALL send a parameter set message for the requested
parameter and value without waiting for an acknowledgement, log the transmitted frame,
briefly pause about 10 ms, and return success with the parameter and value echoed in the
result. A send failure SHALL return failure with an error message.

#### Scenario: Writing a clock setting
- **WHEN** a valid parameter value is written while connected
- **THEN** the operation succeeds and reports the parameter and value

### Requirement: Request transactions and retries
The engine SHALL wrap request/reply exchanges with a transaction helper that logs every
transmitted frame and received frame, waits for a reply matching the expected counter,
message type, slot/offset or parameter, ignores stale/unrelated SysEx while waiting, and
retries failed or timed-out requests up to the requested attempt count. Sequence chunk
reads and setting reads SHALL use a 650 ms timeout and two attempts by default. The
rolling counter SHALL increment modulo 128 and reset on connect.

#### Scenario: Unrelated reply is skipped
- **WHEN** a reply arrives with a different counter or parameter while awaiting a response
- **THEN** the transaction keeps waiting for a matching reply until timeout or success

#### Scenario: Timed-out request is retried
- **WHEN** no matching reply arrives on the first attempt
- **THEN** the engine logs that the request timed out and sends it again up to the attempt limit

### Requirement: Cancellation and interruptible waits
The engine SHALL expose cooperative cancellation of the current operation. Pauses and
progress between chunks, slots, and settings SHALL be interruptible on cancellation or
shutdown. Cancelled read, write, and setting operations SHALL terminate promptly with a
cancelled/error result rather than continuing the remaining work.

#### Scenario: Cancelling a multi-slot write
- **WHEN** cancellation is requested during a sequence write
- **THEN** remaining slots are not sent and the result indicates cancellation

### Requirement: Activity logging
The engine SHALL attach ordered log lines with levels Info, Tx, Rx, and Error to every
operation result. Transmitted and received SysEx SHALL be logged as uppercase hex with
space-separated bytes, connection and outcome messages SHALL be logged as Info, and send
or timeout failures SHALL be logged as Error. Log levels SHALL map to short tags `INFO`,
`TX`, `RX`, and `ERR`.

#### Scenario: Connection logs include identity traffic
- **WHEN** a connection operation completes
- **THEN** its log includes an Info opening entry, the TX identity request, and the RX identity reply

#### Scenario: Log level tags
- **WHEN** a `LogLevel` is converted to its tag
- **THEN** Info/Tx/Rx/Error map to `INFO`/`TX`/`RX`/`ERR`
