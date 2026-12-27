// Brutality — in-process virtual MicroBrute (demo mode + tests).
//
// It speaks the same SysEx dialect as the real instrument, so the whole
// application can be exercised end-to-end without hardware attached.

#include "midi_transport.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "protocol.h"
#include "sequence.h"

namespace mb {

namespace {

struct MockDevice {
    std::mutex mutex;
    Project project = makeDemoProject();
    DeviceSettings settings{16, 2, 0, true};
    std::string firmware = "1.0.3.2";
    bool initialized = false;
    std::vector<std::vector<uint8_t>> midiMessages;
    std::deque<std::vector<uint8_t>> hostMidiIn;
};

MockDevice& mockDevice() {
    static MockDevice device;
    return device;
}

constexpr int kMockLatencyMs = 4;

uint8_t settingValue(const DeviceSettings& settings, uint8_t param) {
    switch (param) {
        case sysex::kParamStepLength:
            return settings.stepLength;
        case sysex::kParamGateLength:
            return settings.gateLength;
        case sysex::kParamSync:
            return settings.sync;
        default:
            return 0;
    }
}

std::vector<uint8_t> parameterReply(uint8_t counter, uint8_t param, uint8_t value) {
    // F0 00 20 6B 05 01 SN 01 param value 00 00 00 00 00 00 F7
    return {0xF0, 0x00, 0x20, 0x6B, 0x05, 0x01, static_cast<uint8_t>(counter & 0x7F), 0x01, param,
            static_cast<uint8_t>(value & 0x7F), 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF7};
}

class MockMicroBruteTransport final : public MidiTransport {
public:
    ~MockMicroBruteTransport() override { close(); }

    bool open(const std::string& portId, std::string& error) override {
        if (portId.rfind("demo:", 0) != 0) {
            error = "The virtual MicroBrute only accepts the demo port";
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(mockDevice().mutex);
            if (!mockDevice().initialized) {
                mockDevice().project = makeDemoProject();
                mockDevice().settings = DeviceSettings{16, 2, 0, true};
                mockDevice().initialized = true;
            }
        }
        open_ = true;
        replies_.clear();
        return true;
    }

    void close() override {
        open_ = false;
        replies_.clear();
    }

    bool isOpen() const override { return open_; }

    std::string description() const override { return "Virtual MicroBrute (Demo)"; }

    bool sendSysex(const std::vector<uint8_t>& wire) override {
        if (!open_ || wire.size() < 6 || wire.front() != 0xF0 || wire.back() != 0xF7) return false;
        std::lock_guard<std::mutex> lock(mockDevice().mutex);

        // Universal identity request.
        if (wire.size() == 6 && wire[1] == 0x7E && wire[3] == 0x06 && wire[4] == 0x01) {
            uint8_t v[4] = {0, 0, 0, 0};
            if (mockDevice().firmware.size() == 7) {
                v[0] = static_cast<uint8_t>(mockDevice().firmware[0] - '0');
                v[1] = static_cast<uint8_t>(mockDevice().firmware[2] - '0');
                v[2] = static_cast<uint8_t>(mockDevice().firmware[4] - '0');
                v[3] = static_cast<uint8_t>(mockDevice().firmware[6] - '0');
            }
            queueReply({0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x20, 0x6B, 0x04, 0x00, 0x02, 0x01, v[0], v[1], v[2], v[3],
                        0xF7});
            return true;
        }

        // Arturia SysEx: F0 00 20 6B 05 01 SN type ...
        if (wire.size() < 10 || wire[1] != 0x00 || wire[2] != 0x20 || wire[3] != 0x6B || wire[4] != 0x05 ||
            wire[5] != 0x01) {
            return true;  // Not ours; real hardware would ignore it too.
        }
        const uint8_t counter = wire[6];
        const uint8_t type = wire[7];

        if (type == sysex::kTypeGetSequence && wire[8] == sysex::kSubtypeGetSequence) {
            handleGetSequence(counter, wire[9] & 0x07, wire[10], wire[11] == 0x20 ? 0x20 : wire[11]);
            return true;
        }
        if (type == sysex::kTypeSetSequence && wire[8] == sysex::kSubtypeSequence) {
            if (wire.size() >= sysex::kSequenceMessageSize) handleSetSequence(wire);
            return true;
        }
        if (type == 0x00) {
            const uint8_t param = static_cast<uint8_t>((wire[8] - 1) & 0x7F);
            queueReply(parameterReply(counter, param, settingValue(mockDevice().settings, param)));
            return true;
        }
        if (type == sysex::kTypeParameter && wire.size() >= 11) {
            const uint8_t param = wire[8];
            const uint8_t value = wire[9];
            switch (param) {
                case sysex::kParamStepLength:
                    if (value == 4 || value == 8 || value == 16 || value == 32) mockDevice().settings.stepLength = value;
                    break;
                case sysex::kParamGateLength:
                    if (value >= 1 && value <= 3) mockDevice().settings.gateLength = value;
                    break;
                case sysex::kParamSync:
                    if (value <= 2) mockDevice().settings.sync = value;
                    break;
                default:
                    break;
            }
            return true;
        }
        return true;
    }

    bool sendMidi(const std::vector<uint8_t>& message) override {
        if (!open_ || message.size() < 2 || message.size() > 3) return false;
        if (message[0] < 0x80 || message[0] >= 0xF0) return false;
        for (size_t i = 1; i < message.size(); ++i) {
            if (message[i] >= 0x80) return false;
        }
        std::lock_guard<std::mutex> lock(mockDevice().mutex);
        mockDevice().midiMessages.push_back(message);
        return true;
    }

    bool receiveSysex(std::vector<uint8_t>& wire, int timeoutMs) override {
        if (!open_) return false;
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));
        for (;;) {
            if (!replies_.empty()) {
                if (Clock::now() >= replies_.front().due) {
                    wire = std::move(replies_.front().wire);
                    replies_.pop_front();
                    return true;
                }
                if (timeoutMs >= 0 && Clock::now() >= deadline) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            if (timeoutMs >= 0) {
                auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
                if (remaining > 0) std::this_thread::sleep_for(std::chrono::milliseconds(std::min<long long>(remaining, 5)));
                if (Clock::now() >= deadline) return false;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }

    bool receiveMidi(std::vector<uint8_t>& message, int timeoutMs) override {
        if (!open_) return false;
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));
        for (;;) {
            {
                std::lock_guard<std::mutex> lock(mockDevice().mutex);
                if (!mockDevice().hostMidiIn.empty()) {
                    message = std::move(mockDevice().hostMidiIn.front());
                    mockDevice().hostMidiIn.pop_front();
                    return true;
                }
            }
            if (timeoutMs >= 0) {
                if (Clock::now() >= deadline) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }

private:
    struct PendingReply {
        std::chrono::steady_clock::time_point due;
        std::vector<uint8_t> wire;
    };

    void queueReply(std::vector<uint8_t> wire) {
        replies_.push_back({std::chrono::steady_clock::now() + std::chrono::milliseconds(kMockLatencyMs),
                            std::move(wire)});
    }

    void handleGetSequence(uint8_t counter, uint8_t slot, uint8_t offset, uint8_t requestedLength) {
        std::array<uint8_t, 32> data{};
        data.fill(kEmpty);
        if (slot < kNumSequences) {
            const Sequence& seq = mockDevice().project[slot];
            const int start = offset;
            for (int i = 0; i < 32; ++i) {
                const int pos = start + i;
                if (pos < seq.length) data[static_cast<size_t>(i)] = seq.steps[static_cast<size_t>(pos)];
            }
        }
        // GET replies echo the chunk size (0x20), with trailing zeros after the sequence end.
        (void)requestedLength;
        queueReply(sysex::setSequenceMessage(slot, offset, data.data(), 32, counter));
    }

    void handleSetSequence(const std::vector<uint8_t>& wire) {
        const uint8_t slot = wire[9] & 0x07;
        const uint8_t offset = wire[10];
        int count = std::min<int>(wire[11], 32);
        if (offset != 0 && offset != 32) return;

        std::array<uint8_t, 64> raw{};
        Sequence& seq = mockDevice().project[slot];
        for (int i = 0; i < seq.length; ++i) raw[static_cast<size_t>(i)] = seq.steps[static_cast<size_t>(i)];

        // First chunk replaces the whole slot; this mirrors the device behaviour
        // needed to shorten a previously 64-step pattern.
        if (offset == 0) raw.fill(kEmpty);

        for (int i = 0; i < count; ++i) {
            const uint8_t value = wire[12 + static_cast<size_t>(i)];
            if (value == kEmpty) break;
            const int pos = offset + i;
            if (pos < 64) raw[static_cast<size_t>(pos)] = value & 0x7F;
        }

        int length = 0;
        while (length < 64 && raw[static_cast<size_t>(length)] != kEmpty) ++length;
        seq.clear();
        for (int i = 0; i < length; ++i) {
            const uint8_t value = raw[static_cast<size_t>(i)];
            if (value == kRest) {
                seq.setRest(i);
            } else if (value >= kMinNote && value <= kMaxNote) {
                seq.setNote(i, value);
            } else {
                seq.setRest(i);
            }
        }
    }

    bool open_ = false;
    std::deque<PendingReply> replies_;
};

}  // namespace

std::unique_ptr<MidiTransport> makeMockTransport() {
    return std::make_unique<MockMicroBruteTransport>();
}

void resetMockDevice() {
    std::lock_guard<std::mutex> lock(mockDevice().mutex);
    mockDevice().project = makeDemoProject();
    mockDevice().settings = DeviceSettings{16, 2, 0, true};
    mockDevice().initialized = false;
    mockDevice().midiMessages.clear();
    mockDevice().hostMidiIn.clear();
}

std::vector<std::vector<uint8_t>> takeMockMidiMessages() {
    std::lock_guard<std::mutex> lock(mockDevice().mutex);
    std::vector<std::vector<uint8_t>> out;
    out.swap(mockDevice().midiMessages);
    return out;
}

void mockSendMidiInput(const std::vector<uint8_t>& message) {
    if (message.size() < 2 || message.size() > 3 || message[0] < 0x80 || message[0] >= 0xF0) return;
    std::lock_guard<std::mutex> lock(mockDevice().mutex);
    mockDevice().hostMidiIn.push_back(message);
}

}  // namespace mb
