// Brutality — MIDI transport abstraction (ALSA sequencer, PipeWire, built-in demo device).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mb {

constexpr const char* kDemoPortId = "demo:virtual";

struct MidiPortInfo {
    std::string id;          // "alsa:28:0", "pipewire:<node>:<group>" or "demo:virtual"
    std::string clientName;  // client name, e.g. "MicroBrute"
    std::string portName;    // port name, e.g. "MicroBrute MIDI 1"
    int client = -1;
    int port = -1;
    bool isMicroBrute = false;
    bool isDemo = false;
    bool isPipewire = false;
};

std::string portLabel(const MidiPortInfo& port);

// Full-duplex SysEx transport. Every message passed to / returned from these
// methods includes the leading F0 and trailing F7 bytes.
class MidiTransport {
public:
    virtual ~MidiTransport() = default;
    virtual bool open(const std::string& portId, std::string& error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual bool sendSysex(const std::vector<uint8_t>& wire) = 0;
    // Sends a short channel MIDI message (status + 1-2 data bytes, no F0/F7).
    virtual bool sendMidi(const std::vector<uint8_t>& message) = 0;
    virtual bool receiveSysex(std::vector<uint8_t>& wire, int timeoutMs) = 0;
    // Receives a short channel MIDI message (note on/off, CC, ...), no SysEx framing.
    virtual bool receiveMidi(std::vector<uint8_t>& message, int timeoutMs) = 0;
    virtual std::string description() const = 0;
};

// Real hardware: ALSA sequencer client ("default").
std::vector<MidiPortInfo> listAlsaMidiPorts();
std::unique_ptr<MidiTransport> makeAlsaTransport();

// Real hardware over PipeWire's native MIDI API (optional build dependency).
std::vector<MidiPortInfo> listPipewireMidiPorts();
std::unique_ptr<MidiTransport> makePipewireTransport();
bool pipewireSupportAvailable();

// Virtual MicroBrute used for the demo mode and the automated tests.
std::unique_ptr<MidiTransport> makeMockTransport();
// Restores the virtual device to its factory demo patterns (primarily for tests).
void resetMockDevice();
// Returns and clears the short MIDI messages received by the virtual device (primarily for tests).
std::vector<std::vector<uint8_t>> takeMockMidiMessages();
// Injects a short MIDI input message as if played on the virtual device (primarily for tests).
void mockSendMidiInput(const std::vector<uint8_t>& message);

// Chooses the transport implementation from the port id prefix.
std::unique_ptr<MidiTransport> makeTransport(const std::string& portId);

}  // namespace mb
