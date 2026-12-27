// Brutality — background SysEx engine.
//
// All blocking MIDI I/O runs on one worker thread. The UI queues commands and
// polls completed results, so USB timeouts never freeze the window.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "midi_transport.h"
#include "sequence.h"

namespace mb {

enum class OpKind { Connect, Disconnect, ReadAll, ReadSettings, WriteSequences, WriteSetting };

enum class LogLevel { Info, Tx, Rx, Error };

struct LogLine {
    LogLevel level = LogLevel::Info;
    std::string text;
};

struct Command {
    OpKind kind = OpKind::Connect;
    std::string portId;
    std::string portLabel;
    std::vector<int> slots;  // WriteSequences
    Project project{};       // WriteSequences source data
    uint8_t param = 0;       // WriteSetting
    uint8_t value = 0;       // WriteSetting
};

struct OpResult {
    uint64_t id = 0;
    OpKind kind = OpKind::Connect;
    bool ok = false;
    std::string message;  // human-readable outcome, also used for errors
    std::string firmware;
    std::string connectedPortId;
    std::string connectedPortLabel;

    Project project{};  // ReadAll: valid slots are marked in slotKnown
    std::array<bool, kNumSequences> slotKnown{};
    std::vector<int> writtenSlots;
    std::vector<int> failedSlots;

    DeviceSettings settings;
    bool settingsKnown = false;
    uint8_t param = 0;
    uint8_t value = 0;

    std::vector<LogLine> logs;
};

struct ProgressInfo {
    bool active = false;
    int done = 0;
    int total = 0;
    std::string label;
};

class MidiEngine {
public:
    MidiEngine();
    ~MidiEngine();

    MidiEngine(const MidiEngine&) = delete;
    MidiEngine& operator=(const MidiEngine&) = delete;

    // Queues a command for the worker and returns its operation id.
    uint64_t enqueue(Command command);
    // Queues a short channel MIDI message (e.g. note on/off) for immediate sending.
    bool sendMidiMessage(std::vector<uint8_t> message);
    // Pops one received short channel MIDI message (e.g. note played on the device), if any.
    bool pollMidiInput(std::vector<uint8_t>& message);
    // Pops one completed operation, if any.
    bool pollResult(OpResult& result);
    // Requests cancellation of the currently running operation.
    void cancelCurrent();
    ProgressInfo progress() const;
    void shutdown();

private:
    struct QueuedCommand {
        uint64_t id = 0;
        Command command;
    };

    void workerLoop();
    void execute(const QueuedCommand& queued, OpResult& result);

    void opConnect(const Command& command, OpResult& result);
    void opReadAll(OpResult& result);
    void opReadSettings(OpResult& result);
    void opWriteSequences(const Command& command, OpResult& result);
    void opWriteSetting(const Command& command, OpResult& result);

    bool handshake(OpResult& result);
    bool transact(OpResult& result, const std::vector<uint8_t>& request, uint8_t counter, int timeoutMs, int attempts,
                  const std::function<bool(const std::vector<uint8_t>&)>& match);
    bool readSequenceChunk(OpResult& result, int slot, uint8_t offset, std::array<uint8_t, 32>& data);
    bool readSettingValue(OpResult& result, uint8_t param, uint8_t& value, int attempts = 2);
    uint8_t nextCounter();
    void appendLog(OpResult& result, LogLevel level, const std::string& text);
    bool sleepInterruptible(int milliseconds);
    void setProgress(int done, int total, const std::string& label);

    std::thread worker_;
    mutable std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<QueuedCommand> queue_;
    std::deque<std::vector<uint8_t>> midiQueue_;
    bool stopping_ = false;
    uint64_t nextId_ = 1;

    mutable std::mutex resultMutex_;
    std::deque<OpResult> results_;

    mutable std::mutex inputMutex_;
    std::deque<std::vector<uint8_t>> inputQueue_;

    mutable std::mutex progressMutex_;
    ProgressInfo progress_;

    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> stopRequested_{false};

    // Owned exclusively by the worker thread.
    std::unique_ptr<MidiTransport> transport_;
    uint8_t seqCounter_ = 0;
    bool connected_ = false;
    std::string firmware_;
};

// Convenience: converts a log level to a short tag for the activity window.
const char* logLevelTag(LogLevel level);

}  // namespace mb
