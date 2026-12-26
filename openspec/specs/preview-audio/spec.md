# Preview Audio and Playback Specification

## Purpose

Define the optional built-in preview synthesizer, pattern transport playback, step
audition, tempo handling, and graceful behavior when no audio device is available.

## Requirements

### Requirement: Preview synth initialization and fallback
The system SHALL initialize an optional SDL audio output at application startup using a
48 kHz mono signed 16-bit stream with 512-sample buffers, allowing frequency and sample
count changes. Synchronization SHALL be non-fatal: if SDL audio initialization fails,
the system SHALL record the error, remain operational, and expose audio availability as
false. Setting `BRUTESEQ_NO_AUDIO` to any non-empty value other than `0` SHALL disable
audio initialization with an explanatory error. Shutdown SHALL close the audio device and
release any audio subsystem opened by the synth.

#### Scenario: Audio disabled by environment
- **WHEN** `BRUTESEQ_NO_AUDIO=1` is set
- **THEN** the preview synth reports unavailable and an error mentioning `BRUTESEQ_NO_AUDIO`

#### Scenario: Missing audio device is non-fatal
- **WHEN** no SDL audio device can be opened
- **THEN** the application continues to run and the UI shows `NO AUDIO`

### Requirement: Synth voice rendering
The preview synth SHALL generate a monophonic voice for a triggered MIDI note using a
polyBLEP sawtooth mixed with a square sub-oscillator at half frequency, filtered by a
two-pole low-pass near 1.9 kHz with a soft saturation output and a short attack/decay/
release envelope. `noteOn` SHALL clamp MIDI notes to 0–127, clamp duration to
30–8000 ms, and trigger a new voice. `silence` SHALL cause a fast fade to silence without
blocking the caller. Calls to `noteOn` from the main thread SHALL be thread-safe relative
to the audio callback.

#### Scenario: Note trigger starts the voice
- **WHEN** `noteOn` is called with a valid note while audio is available
- **THEN** the audio callback produces non-zero samples for approximately the requested duration and then decays to silence

#### Scenario: Silence stops the voice
- **WHEN** `silence` is requested during playback
- **THEN** the active voice enters release and quickly fades out

### Requirement: Pattern playback transport
The system SHALL support Stopped, Playing, and Paused preview states for the selected
sequence. Playback SHALL start from the currently selected step when it is within the
sequence, otherwise from step 0; it SHALL refuse to start an empty sequence with an
informational toast. Pausing SHALL silence the synth; resuming SHALL restart timing on
the current step and retrigger it. Stopping SHALL reset the playhead and silence the
synth. Playback SHALL stop automatically if the selected sequence changes, the sequence
becomes empty, the playhead no longer fits the sequence, or playback is started/stopped
by another action. Changing the selected sequence while playing SHALL stop playback.
Playback SHALL loop by default and support toggling loop mode.

#### Scenario: Empty sequence cannot play
- **WHEN** play is requested on an empty sequence
- **THEN** playback stays stopped and an informational message is shown

#### Scenario: Selecting another sequence stops playback
- **WHEN** playback is active for sequence 1 and sequence 2 is selected
- **THEN** playback stops and the synth is silenced

#### Scenario: Pausing and resuming keeps the step
- **WHEN** playback at step 3 is paused and then resumed
- **THEN** the step remains 3 and is retriggered when playback resumes

### Requirement: Tempo and step timing
The transport SHALL default to 110 BPM and clamp tempo to 40–220 BPM. Step duration SHALL
be derived from the effective step length setting (4, 8, 16, or 32; default 16 when
unknown) as `(60000 / BPM) / (stepLength / 4)`. The playhead SHALL advance based on
elapsed wall-clock time and trigger each new step, guarding against large frame jumps.
The effective step length SHALL follow the device clock settings whenever they are known.

#### Scenario: Step length changes step duration
- **WHEN** BPM is 120 and the effective step length changes from 1/16 (16) to 1/8 (8)
- **THEN** each step duration doubles

#### Scenario: Playhead advances and wraps
- **WHEN** playback reaches the end of the sequence while looping is enabled
- **THEN** the playhead wraps to step 0 and continues playing

#### Scenario: Non-looping playback finishes
- **WHEN** playback reaches the end of the sequence while looping is disabled
- **THEN** playback stops, the playhead resets, and the synth is silenced

### Requirement: Gate length and step triggering
During playback SHALL trigger the preview synth only for steps holding notes, using the
device gate length to scale the note duration as short 0.35, medium 0.6, or long 0.9 of
the step duration, clamped to 35–1400 ms. Rest steps SHALL produce no sound. Auditioning
the selected step SHALL require a selected note within the sequence and available audio;
the audition duration SHALL be `stepDuration × 1.3` clamped to 130–520 ms. When audio is
unavailable, audition SHALL show an informational toast instead of playing.

#### Scenario: Rest steps stay silent
- **WHEN** the playhead passes a rest step
- **THEN** no note is triggered for that step

#### Scenario: Audition requires a note and audio
- **WHEN** the selected step is a rest or preview audio is unavailable
- **THEN** auditioning does not trigger the synth and reports an informational message

### Requirement: Live MIDI synth output
The transport SHALL provide a Synth output mode that plays the selected edited sequence
directly on the connected MicroBrute's synthesizer over USB/MIDI using standard MIDI
channel voice Note On and Note Off messages (channel 1), without writing or saving the
sequence to the device's internal memory and without marking sequences as modified on the
device. Synth mode SHALL be available only while connected and not busy, SHALL share the
transport tempo, step length, gate length, loop, and playhead behavior, and SHALL stop
playback and send note-offs / All Notes Off when pausing, stopping, switching output,
changing sequences, disconnecting, or starting a device operation. Note auditioning in
Synth mode SHALL send the selected note to the synth instead of the built-in preview.
Switching back to Preview SHALL use the built-in preview audio.

#### Scenario: Sequence plays without device write
- **WHEN** the user enables Synth output and starts playback
- **THEN** note on/off messages are sent for the sequence steps and no sequence SysEx write is performed

#### Scenario: Synth mode requires a connection
- **WHEN** no MicroBrute is connected
- **THEN** Synth output is unavailable and the play action explains that a connection is required

#### Scenario: Stop releases the synth note
- **WHEN** synth playback or audition is stopped or paused
- **THEN** a note off / All Notes Off message is sent and the active note is cleared

### Requirement: Transport bar controls
The UI SHALL provide play/pause and stop buttons, a loop toggle, tempo controls with
−/+ buttons, scroll-wheel adjustment, Shift increments of 10 BPM, and double-click reset
to 110 BPM, plus an audition button, a Synth output toggle, and an audio-status indicator
showing `AUDIO READY` or `NO AUDIO`. The playhead readout SHALL show the current or
selected step and total length, a progress bar, and the effective note division (1/4, 1/8,
1/16, or 1/32). The grid and pitch lane SHALL visibly highlight the playing step while
playback is active on the displayed sequence.

#### Scenario: Tempo is clamped
- **WHEN** the user requests tempo below 40 or above 220 BPM
- **THEN** the tempo clamps to 40 or 220 BPM respectively

#### Scenario: Audio status is visible
- **WHEN** the preview synth is unavailable
- **THEN** the transport displays `NO AUDIO` and clicking the indicator explains the error
