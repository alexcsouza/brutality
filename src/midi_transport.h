// BruteSeq — MIDI transport abstraction (ALSA sequencer + built-in demo device).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mb {

constexpr const char* kDemoPortId = "demo:virtual";

struct MidiPortInfo {
    std::string id;          // "alsa:28:0" or "demo:virtual"
    std::string clientName;  // ALSA client name, e.g. "MicroBrute"
    std::string portName;    // ALSA port name, e.g. "MicroBrute MIDI 1"
    int client = -1;
    int port = -1;
    bool isMicroBrute = false;
    bool isDemo = false;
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
    virtual bool receiveSysex(std::vector<uint8_t>& wire, int timeoutMs) = 0;
    virtual std::string description() const = 0;
};

// Real hardware: ALSA sequencer client ("default").
std::vector<MidiPortInfo> listAlsaMidiPorts();
std::unique_ptr<MidiTransport> makeAlsaTransport();

// Virtual MicroBrute used for the demo mode and the automated tests.
std::unique_ptr<MidiTransport> makeMockTransport();
// Restores the virtual device to its factory demo patterns (primarily for tests).
void resetMockDevice();

// Chooses the transport implementation from the port id prefix.
std::unique_ptr<MidiTransport> makeTransport(const std::string& portId);

}  // namespace mb
