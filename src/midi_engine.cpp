#include "midi_engine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "protocol.h"

namespace mb {

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kReplyTimeoutMs = 650;
constexpr int kReplyAttempts = 2;
constexpr int kHandshakeTimeoutMs = 900;
constexpr int kChunkSpacingMs = 15;
constexpr int kSequenceSpacingMs = 24;

std::string slotLabel(int slot) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d", slot + 1);
    return buf;
}

void appendChunk(Sequence& seq, const std::array<uint8_t, 32>& data) {
    for (uint8_t byte : data) {
        if (byte == kEmpty) break;
        if (seq.length >= kMaxSteps) break;
        if (byte == kRest) {
            seq.setRest(seq.length);
        } else if (byte >= kMinNote && byte <= kMaxNote) {
            seq.setNote(seq.length, byte);
        } else {
            seq.setRest(seq.length);
        }
    }
}

bool chunkHasTerminator(const std::array<uint8_t, 32>& data) {
    return std::find(data.begin(), data.end(), kEmpty) != data.end();
}

bool stepLengthValid(uint8_t value) {
    return value == 4 || value == 8 || value == 16 || value == 32;
}

bool gateLengthValid(uint8_t value) {
    return value >= 1 && value <= 3;
}

bool syncValid(uint8_t value) {
    return value <= 2;
}

}  // namespace

const char* logLevelTag(LogLevel level) {
    switch (level) {
        case LogLevel::Info:
            return "INFO";
        case LogLevel::Tx:
            return "TX";
        case LogLevel::Rx:
            return "RX";
        case LogLevel::Error:
            return "ERR";
    }
    return "INFO";
}

MidiEngine::MidiEngine() {
    worker_ = std::thread(&MidiEngine::workerLoop, this);
}

MidiEngine::~MidiEngine() {
    shutdown();
}

uint64_t MidiEngine::enqueue(Command command) {
    QueuedCommand queued;
    queued.command = std::move(command);
    uint64_t id = 0;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        id = nextId_++;
        queued.id = id;
        queue_.push_back(std::move(queued));
    }
    queueCv_.notify_one();
    return id;
}

bool MidiEngine::sendMidiMessage(std::vector<uint8_t> message) {
    if (message.size() < 2 || message.size() > 3) return false;
    if (message[0] < 0x80 || message[0] >= 0xF0) return false;
    for (size_t i = 1; i < message.size(); ++i) {
        if (message[i] >= 0x80) return false;
    }
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (stopping_) return false;
        // Keep the realtime queue bounded if a consumer never drains it.
        if (midiQueue_.size() >= 128) midiQueue_.pop_front();
        midiQueue_.push_back(std::move(message));
    }
    queueCv_.notify_one();
    return true;
}

bool MidiEngine::pollMidiInput(std::vector<uint8_t>& message) {
    std::lock_guard<std::mutex> lock(inputMutex_);
    if (inputQueue_.empty()) return false;
    message = std::move(inputQueue_.front());
    inputQueue_.pop_front();
    return true;
}

bool MidiEngine::pollResult(OpResult& result) {
    std::lock_guard<std::mutex> lock(resultMutex_);
    if (results_.empty()) return false;
    result = std::move(results_.front());
    results_.pop_front();
    return true;
}

void MidiEngine::cancelCurrent() {
    cancelRequested_.store(true, std::memory_order_relaxed);
}

ProgressInfo MidiEngine::progress() const {
    std::lock_guard<std::mutex> lock(progressMutex_);
    return progress_;
}

void MidiEngine::shutdown() {
    bool expected = false;
    if (!stopRequested_.compare_exchange_strong(expected, true)) return;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopping_ = true;
    }
    cancelRequested_.store(true, std::memory_order_relaxed);
    queueCv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (transport_) {
        if (connected_ && transport_->isOpen()) transport_->sendMidi({0xB0, 123, 0});
        transport_->close();
        transport_.reset();
    }
}

void MidiEngine::workerLoop() {
    for (;;) {
        QueuedCommand queued;
        std::vector<uint8_t> midiMessage;
        bool hasCommand = false;
        bool hasOutputMidi = false;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            auto ready = [&] { return stopping_ || !queue_.empty() || !midiQueue_.empty(); };
            if (connected_ && transport_ && !stopping_) {
                queueCv_.wait_for(lock, std::chrono::milliseconds(5), ready);
            } else {
                queueCv_.wait(lock, ready);
            }
            if (stopping_ && queue_.empty() && midiQueue_.empty()) break;
            // Drain live performance messages first so note-offs are never stuck
            // behind a queued SysEx operation.
            if (!midiQueue_.empty()) {
                midiMessage = std::move(midiQueue_.front());
                midiQueue_.pop_front();
                hasOutputMidi = true;
            } else if (!queue_.empty()) {
                queued = std::move(queue_.front());
                queue_.pop_front();
                hasCommand = true;
            }
        }

        if (hasOutputMidi) {
            if (connected_ && transport_ && transport_->isOpen()) transport_->sendMidi(midiMessage);
            continue;
        }
        if (!hasCommand) {
            if (connected_ && transport_ && transport_->isOpen()) {
                std::vector<uint8_t> incoming;
                if (transport_->receiveMidi(incoming, 0)) {
                    std::lock_guard<std::mutex> lock(inputMutex_);
                    if (inputQueue_.size() >= 256) inputQueue_.pop_front();
                    inputQueue_.push_back(std::move(incoming));
                }
            }
            continue;
        }

        cancelRequested_.store(false, std::memory_order_relaxed);
        setProgress(0, 0, "Working...");
        OpResult result;
        result.id = queued.id;
        result.kind = queued.command.kind;
        execute(queued, result);
        setProgress(0, 0, "");
        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            progress_.active = false;
        }
        {
            std::lock_guard<std::mutex> lock(resultMutex_);
            results_.push_back(std::move(result));
        }
    }
}

void MidiEngine::execute(const QueuedCommand& queued, OpResult& result) {
    const Command& command = queued.command;
    switch (command.kind) {
        case OpKind::Connect:
            opConnect(command, result);
            break;
        case OpKind::Disconnect:
            appendLog(result, LogLevel::Info, "Disconnecting from the device");
            {
                std::lock_guard<std::mutex> lock(inputMutex_);
                inputQueue_.clear();
            }
            if (transport_) {
                if (connected_ && transport_->isOpen()) transport_->sendMidi({0xB0, 123, 0});
                transport_->close();
            }
            transport_.reset();
            connected_ = false;
            firmware_.clear();
            result.ok = true;
            result.message = "Disconnected.";
            break;
        case OpKind::ReadAll:
            opReadAll(result);
            break;
        case OpKind::ReadSettings:
            opReadSettings(result);
            break;
        case OpKind::WriteSequences:
            opWriteSequences(command, result);
            break;
        case OpKind::WriteSetting:
            opWriteSetting(command, result);
            break;
    }
}

void MidiEngine::opConnect(const Command& command, OpResult& result) {
    {
        std::lock_guard<std::mutex> lock(inputMutex_);
        inputQueue_.clear();
    }
    if (transport_) {
        if (connected_ && transport_->isOpen()) transport_->sendMidi({0xB0, 123, 0});
        transport_->close();
        transport_.reset();
    }
    connected_ = false;
    firmware_.clear();
    seqCounter_ = 0;

    transport_ = makeTransport(command.portId);
    std::string error;
    if (!transport_->open(command.portId, error)) {
        transport_.reset();
        result.ok = false;
        result.message = "Could not open the MIDI port: " + error;
        appendLog(result, LogLevel::Error, result.message);
        return;
    }
    appendLog(result, LogLevel::Info, "Opened " + transport_->description());

    setProgress(0, 0, "Connecting...");
    if (!handshake(result)) {
        const std::string deviceName = command.portLabel.empty() ? transport_->description() : command.portLabel;
        if (transport_) transport_->close();
        transport_.reset();
        result.ok = false;
        result.message = cancelRequested_.load()
                             ? "Connection cancelled."
                             : "No MicroBrute handshake from " + deviceName +
                                   ". Check that the synth is powered on, connected by USB and not in use by another app.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }

    connected_ = true;
    result.ok = true;
    result.firmware = firmware_;
    result.connectedPortId = command.portId;
    result.connectedPortLabel = command.portLabel.empty() ? transport_->description() : command.portLabel;
    result.message = "Connected to " + result.connectedPortLabel + " (firmware " + firmware_ + ").";
    appendLog(result, LogLevel::Info, result.message);
}

bool MidiEngine::handshake(OpResult& result) {
    const std::vector<uint8_t> request = sysex::identityRequest();
    for (int attempt = 0; attempt < kReplyAttempts; ++attempt) {
        if (cancelRequested_.load()) return false;
        appendLog(result, LogLevel::Tx, sysex::hexString(request));
        if (!transport_ || !transport_->isOpen() || !transport_->sendSysex(request)) {
            appendLog(result, LogLevel::Error, "Could not send the identity request");
            if (!sleepInterruptible(60)) return false;
            continue;
        }
        const auto deadline = Clock::now() + std::chrono::milliseconds(kHandshakeTimeoutMs);
        for (;;) {
            if (cancelRequested_.load()) return false;
            const auto now = Clock::now();
            if (now >= deadline) break;
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            std::vector<uint8_t> reply;
            if (!transport_->receiveSysex(reply, static_cast<int>(std::max<long long>(1, remaining)))) continue;
            appendLog(result, LogLevel::Rx, sysex::hexString(reply));
            std::string version;
            if (sysex::parseIdentityReply(reply, version)) {
                firmware_ = version;
                return true;
            }
        }
        if (attempt + 1 < kReplyAttempts) appendLog(result, LogLevel::Info, "No identity reply yet; retrying");
    }
    return false;
}

bool MidiEngine::transact(OpResult& result, const std::vector<uint8_t>& request, uint8_t counter, int timeoutMs,
                          int attempts, const std::function<bool(const std::vector<uint8_t>&)>& match) {
    (void)counter;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (cancelRequested_.load()) return false;
        appendLog(result, LogLevel::Tx, sysex::hexString(request));
        if (!transport_ || !transport_->isOpen() || !transport_->sendSysex(request)) {
            appendLog(result, LogLevel::Error, "SysEx send failed");
            if (!sleepInterruptible(40)) return false;
            continue;
        }
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
        for (;;) {
            if (cancelRequested_.load()) return false;
            const auto now = Clock::now();
            if (now >= deadline) break;
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            std::vector<uint8_t> reply;
            if (!transport_->receiveSysex(reply, static_cast<int>(std::max<long long>(1, remaining)))) continue;
            appendLog(result, LogLevel::Rx, sysex::hexString(reply));
            if (match(reply)) return true;
            // Stale or unrelated SysEx: keep waiting for the reply to this request.
        }
        if (attempt + 1 < attempts && !cancelRequested_.load()) {
            appendLog(result, LogLevel::Info, "Reply timed out; retrying request");
        }
    }
    return false;
}

bool MidiEngine::readSequenceChunk(OpResult& result, int slot, uint8_t offset, std::array<uint8_t, 32>& data) {
    const uint8_t counter = nextCounter();
    const std::vector<uint8_t> request = sysex::getSequenceRequest(static_cast<uint8_t>(slot), offset, counter);
    uint8_t reported = 0;
    return transact(result, request, counter, kReplyTimeoutMs, kReplyAttempts,
                    [&](const std::vector<uint8_t>& reply) {
                        return sysex::parseSequenceMessage(reply, counter, static_cast<uint8_t>(slot), offset, data,
                                                           reported);
                    });
}

bool MidiEngine::readSettingValue(OpResult& result, uint8_t param, uint8_t& value, int attempts) {
    const uint8_t counter = nextCounter();
    const std::vector<uint8_t> request = sysex::getParameterRequest(param, counter);
    return transact(result, request, counter, kReplyTimeoutMs, attempts, [&](const std::vector<uint8_t>& reply) {
        return sysex::parseParameterReply(reply, counter, param, value);
    });
}

void MidiEngine::opReadAll(OpResult& result) {
    if (!connected_ || !transport_ || !transport_->isOpen()) {
        result.ok = false;
        result.message = "Not connected to a MicroBrute.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }

    result.project = Project{};
    result.slotKnown.fill(false);
    result.settings = DeviceSettings{};
    result.settingsKnown = false;

    for (int slot = 0; slot < kNumSequences; ++slot) {
        if (cancelRequested_.load()) break;
        setProgress(slot, kNumSequences, "Reading sequence " + slotLabel(slot) + " of 08...");

        Sequence seq;
        bool firstChunkTerminated = false;
        bool failed = false;
        int failedOffset = 0;

        for (int chunk = 0; chunk < 2; ++chunk) {
            const uint8_t offset = static_cast<uint8_t>(chunk * kChunkSize);
            std::array<uint8_t, 32> data{};
            if (!readSequenceChunk(result, slot, offset, data)) {
                failed = true;
                failedOffset = offset;
                break;
            }
            if (chunk == 0) {
                appendChunk(seq, data);
                firstChunkTerminated = chunkHasTerminator(data);
            } else if (!firstChunkTerminated) {
                appendChunk(seq, data);
            }
        }

        if (failed) {
            if (cancelRequested_.load()) {
                result.ok = false;
                result.message = "Reading cancelled.";
            } else {
                result.ok = false;
                result.message = "No complete reply while reading sequence " + slotLabel(slot) + " (offset " +
                                 std::to_string(failedOffset) + "). Check the USB connection and try again.";
            }
            appendLog(result, LogLevel::Error, result.message);
            // Do not hand partial data back to the editor: keep the user's buffer intact.
            result.project = Project{};
            result.slotKnown.fill(false);
            return;
        }

        result.project[static_cast<size_t>(slot)] = seq;
        result.slotKnown[static_cast<size_t>(slot)] = true;
        setProgress(slot + 1, kNumSequences, "Reading sequence " + slotLabel(slot) + " of 08...");
    }

    if (cancelRequested_.load()) {
        result.ok = false;
        result.message = "Reading cancelled.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }

    // Clock settings are a bonus: sequence data is still valid if the device
    // does not answer these three queries.
    setProgress(kNumSequences, kNumSequences, "Reading clock settings...");
    uint8_t step = 0, gate = 0, sync = 0;
    const bool haveStep = readSettingValue(result, sysex::kParamStepLength, step);
    const bool haveGate = haveStep && readSettingValue(result, sysex::kParamGateLength, gate);
    const bool haveSync = haveGate && readSettingValue(result, sysex::kParamSync, sync);
    DeviceSettings settings;
    if (haveStep && haveGate && haveSync && stepLengthValid(step) && gateLengthValid(gate) && syncValid(sync)) {
        settings.stepLength = step;
        settings.gateLength = gate;
        settings.sync = sync;
        settings.known = true;
        result.settings = settings;
        result.settingsKnown = true;
    } else {
        appendLog(result, LogLevel::Info, "Clock settings were not available; using preview defaults");
    }

    result.ok = true;
    result.message = result.settingsKnown ? "Read 8 sequences and clock settings from the MicroBrute."
                                          : "Read 8 sequences from the MicroBrute (clock settings unavailable).";
    appendLog(result, LogLevel::Info, result.message);
}

void MidiEngine::opReadSettings(OpResult& result) {
    if (!connected_ || !transport_ || !transport_->isOpen()) {
        result.ok = false;
        result.message = "Not connected to a MicroBrute.";
        return;
    }
    setProgress(0, 3, "Reading clock settings...");
    uint8_t step = 0, gate = 0, sync = 0;
    bool ok = readSettingValue(result, sysex::kParamStepLength, step);
    if (ok) {
        setProgress(1, 3, "Reading clock settings...");
        ok = readSettingValue(result, sysex::kParamGateLength, gate);
    }
    if (ok) {
        setProgress(2, 3, "Reading clock settings...");
        ok = readSettingValue(result, sysex::kParamSync, sync);
    }
    if (!ok || !stepLengthValid(step) || !gateLengthValid(gate) || !syncValid(sync)) {
        result.ok = false;
        result.message = cancelRequested_.load() ? "Reading cancelled." : "Could not read the clock settings.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }
    result.settings.stepLength = step;
    result.settings.gateLength = gate;
    result.settings.sync = sync;
    result.settings.known = true;
    result.settingsKnown = true;
    result.ok = true;
    result.message = "Clock settings read.";
}

void MidiEngine::opWriteSequences(const Command& command, OpResult& result) {
    if (!connected_ || !transport_ || !transport_->isOpen()) {
        result.ok = false;
        result.message = "Not connected to a MicroBrute.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }

    std::vector<int> slots;
    for (int slot : command.slots) {
        if (slot < 0 || slot >= kNumSequences) continue;
        if (std::find(slots.begin(), slots.end(), slot) == slots.end()) slots.push_back(slot);
    }
    if (slots.empty()) {
        result.ok = false;
        result.message = "No sequences selected to send.";
        return;
    }

    const int total = static_cast<int>(slots.size());
    bool cancelled = false;
    for (int i = 0; i < total; ++i) {
        if (cancelRequested_.load()) {
            cancelled = true;
            break;
        }
        const int slot = slots[static_cast<size_t>(i)];
        setProgress(i, total, "Sending sequence " + slotLabel(slot) + " to the MicroBrute...");
        const Sequence& seq = command.project[static_cast<size_t>(slot)];
        bool slotOk = true;

        auto sendChunk = [&](uint8_t offset, const uint8_t* steps, int count) {
            const uint8_t counter = nextCounter();
            const std::vector<uint8_t> msg =
                sysex::setSequenceMessage(static_cast<uint8_t>(slot), offset, steps, count, counter);
            appendLog(result, LogLevel::Tx, sysex::hexString(msg));
            if (!transport_ || !transport_->isOpen() || !transport_->sendSysex(msg)) {
                appendLog(result, LogLevel::Error, "SysEx send failed");
                return false;
            }
            return true;
        };

        const int firstCount = std::min(seq.length, kChunkSize);
        slotOk = sendChunk(0, seq.steps.data(), firstCount);
        if (slotOk && seq.length > kChunkSize) {
            if (!sleepInterruptible(kChunkSpacingMs)) {
                slotOk = false;
                cancelled = true;
            } else {
                slotOk = sendChunk(static_cast<uint8_t>(kChunkSize), seq.steps.data() + kChunkSize,
                                   seq.length - kChunkSize);
            }
        }

        if (slotOk) {
            result.writtenSlots.push_back(slot);
        } else {
            result.failedSlots.push_back(slot);
            if (cancelRequested_.load()) cancelled = true;
            appendLog(result, LogLevel::Error, "Failed to send sequence " + slotLabel(slot));
            if (!cancelled) {
                // A failure here almost always means the port vanished; stop early.
                break;
            }
        }
        if (i + 1 < total) {
            if (!sleepInterruptible(kSequenceSpacingMs)) {
                cancelled = true;
                break;
            }
        }
    }
    setProgress(total, total, "Finalizing...");

    const bool allGood = !cancelled && result.failedSlots.empty() &&
                         result.writtenSlots.size() == slots.size();
    result.ok = allGood;
    if (allGood) {
        if (result.writtenSlots.size() == 1) {
            result.message = "Sequence " + slotLabel(result.writtenSlots.front()) + " written to the MicroBrute.";
        } else {
            result.message = std::to_string(result.writtenSlots.size()) + " sequences written to the MicroBrute.";
        }
    } else if (cancelled) {
        result.message = "Sending cancelled.";
    } else if (!result.failedSlots.empty()) {
        result.message = "Could not send sequence " + slotLabel(result.failedSlots.front()) +
                         ". Check the USB connection and try again.";
    } else {
        result.message = "Sending did not complete.";
    }
    appendLog(result, allGood ? LogLevel::Info : LogLevel::Error, result.message);
}

void MidiEngine::opWriteSetting(const Command& command, OpResult& result) {
    if (!connected_ || !transport_ || !transport_->isOpen()) {
        result.ok = false;
        result.message = "Not connected to a MicroBrute.";
        return;
    }
    result.param = command.param;
    result.value = command.value;
    const uint8_t counter = nextCounter();
    const std::vector<uint8_t> msg = sysex::setParameterMessage(command.param, command.value, counter);
    setProgress(0, 1, "Updating device clock...");
    appendLog(result, LogLevel::Tx, sysex::hexString(msg));
    if (!transport_->sendSysex(msg)) {
        result.ok = false;
        result.message = "Could not send the clock setting to the MicroBrute.";
        appendLog(result, LogLevel::Error, result.message);
        return;
    }
    sleepInterruptible(10);
    setProgress(1, 1, "Updating device clock...");
    result.ok = true;
    result.message = "Clock setting updated.";
}

uint8_t MidiEngine::nextCounter() {
    uint8_t value = seqCounter_;
    seqCounter_ = static_cast<uint8_t>((seqCounter_ + 1) & 0x7F);
    return value;
}

void MidiEngine::appendLog(OpResult& result, LogLevel level, const std::string& text) {
    result.logs.push_back(LogLine{level, text});
}

bool MidiEngine::sleepInterruptible(int milliseconds) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(milliseconds);
    while (Clock::now() < deadline) {
        if (cancelRequested_.load() || stopRequested_.load()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return !cancelRequested_.load() && !stopRequested_.load();
}

void MidiEngine::setProgress(int done, int total, const std::string& label) {
    std::lock_guard<std::mutex> lock(progressMutex_);
    progress_.active = !label.empty();
    progress_.done = done;
    progress_.total = total;
    progress_.label = label;
}

}  // namespace mb
