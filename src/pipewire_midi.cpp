// BruteSeq — native PipeWire MIDI SysEx transport.
//
// PipeWire is an optional build dependency: when libpipewire-0.3 is not
// available at build time this file provides a graceful stub and the rest of
// the application continues to work with the ALSA and demo transports.

#include "midi_transport.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef BRUTESEQ_HAVE_PIPEWIRE

#include <pipewire/core.h>
#include <pipewire/filter.h>
#include <pipewire/pipewire.h>
#include <pipewire/properties.h>
#include <pipewire/proxy.h>

#include <spa/control/control.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/utils/hook.h>

#if PW_CHECK_VERSION(1, 4, 0)
#define BRUTESEQ_PW_UMP 1
#else
#define BRUTESEQ_PW_UMP 0
#endif

namespace mb {

namespace {

std::string lowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string prop(const spa_dict* dict, const char* key) {
    if (dict == nullptr) return {};
    const char* value = spa_dict_lookup(dict, key);
    return value != nullptr ? std::string(value) : std::string();
}

bool parsePipewirePortId(const std::string& id, uint32_t& node, std::string& group) {
    if (id.rfind("pipewire:", 0) != 0) return false;
    const std::string rest = id.substr(9);
    const size_t colon = rest.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= rest.size()) return false;
    const std::string nodeText = rest.substr(0, colon);
    if (!std::all_of(nodeText.begin(), nodeText.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return false;
    }
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(nodeText.c_str(), &end, 10);
    if (end == nullptr || *end != '\0' || parsed == 0 || parsed > 0x7fffffffUL) return false;
    node = static_cast<uint32_t>(parsed);
    group = rest.substr(colon + 1);
    return !group.empty();
}

std::string stripDirectionSuffix(std::string name) {
    const std::string low = lowerCopy(name);
    for (const char* suffix : {" (playback)", " (capture)"}) {
        const size_t len = std::strlen(suffix);
        if (low.size() >= len && low.compare(low.size() - len, len, suffix) == 0) {
            name.erase(name.size() - len);
            return name;
        }
    }
    return name;
}

struct PwPortRecord {
    uint32_t globalId = 0;
    uint32_t nodeId = 0;
    uint32_t localPortId = 0;
    std::string direction;
    std::string portName;
    std::string alias;
    std::string group;
    std::string formatDsp;
    std::string objectPath;
};

struct PwNodeRecord {
    uint32_t id = 0;
    std::string name;
    std::string description;
    std::string mediaClass;
    std::string objectPath;
};

struct PwSnapshot {
    std::map<uint32_t, PwNodeRecord> nodes;
    std::vector<PwPortRecord> ports;
};

struct RegistryCollector {
    PwSnapshot* snapshot = nullptr;
};

void onRegistryGlobal(void* data, uint32_t id, uint32_t permissions, const char* type, uint32_t version,
                      const spa_dict* props) {
    (void)permissions;
    (void)version;
    auto* collector = static_cast<RegistryCollector*>(data);
    if (collector == nullptr || collector->snapshot == nullptr || type == nullptr) return;
    PwSnapshot& snapshot = *collector->snapshot;

    if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
        PwNodeRecord node;
        node.id = id;
        node.name = prop(props, PW_KEY_NODE_NAME);
        node.description = prop(props, PW_KEY_NODE_DESCRIPTION);
        node.mediaClass = prop(props, PW_KEY_MEDIA_CLASS);
        node.objectPath = prop(props, PW_KEY_OBJECT_PATH);
        snapshot.nodes[id] = std::move(node);
    } else if (std::strcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
        PwPortRecord port;
        port.globalId = id;
        const std::string nodeId = prop(props, PW_KEY_NODE_ID);
        const std::string portId = prop(props, PW_KEY_PORT_ID);
        if (nodeId.empty() || portId.empty()) return;
        port.nodeId = static_cast<uint32_t>(std::strtoul(nodeId.c_str(), nullptr, 10));
        port.localPortId = static_cast<uint32_t>(std::strtoul(portId.c_str(), nullptr, 10));
        port.direction = prop(props, PW_KEY_PORT_DIRECTION);
        port.portName = prop(props, PW_KEY_PORT_NAME);
        port.alias = prop(props, PW_KEY_PORT_ALIAS);
        port.group = prop(props, "port.group");
        port.formatDsp = prop(props, "format.dsp");
        port.objectPath = prop(props, PW_KEY_OBJECT_PATH);
        if (port.direction == "in" || port.direction == "out") snapshot.ports.push_back(std::move(port));
    }
}

struct CoreSyncWait {
    int seq = -1;
    bool done = false;
};

void onCoreDone(void* data, uint32_t id, int seq) {
    (void)id;
    auto* wait = static_cast<CoreSyncWait*>(data);
    if (wait != nullptr && seq == wait->seq) wait->done = true;
}

bool coreRoundtrip(pw_core* core, pw_loop* loop, int timeoutMs) {
    if (core == nullptr || loop == nullptr) return false;
    CoreSyncWait wait;
    pw_core_events events{};
    events.version = PW_VERSION_CORE_EVENTS;
    events.done = &onCoreDone;
    spa_hook hook{};
    pw_core_add_listener(core, &hook, &events, &wait);
    wait.seq = pw_core_sync(core, PW_ID_CORE, 0);
    if (wait.seq < 0) {
        spa_hook_remove(&hook);
        return false;
    }
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(10, timeoutMs));
    while (!wait.done && Clock::now() < deadline) {
        pw_loop_iterate(loop, 10);
    }
    spa_hook_remove(&hook);
    return wait.done;
}

bool collectSnapshot(pw_core* core, pw_loop* loop, PwSnapshot& snapshot, int timeoutMs) {
    snapshot = PwSnapshot{};
    pw_registry* registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
    if (registry == nullptr) return false;
    RegistryCollector collector;
    collector.snapshot = &snapshot;
    pw_registry_events events{};
    events.version = PW_VERSION_REGISTRY_EVENTS;
    events.global = &onRegistryGlobal;
    spa_hook hook{};
    pw_registry_add_listener(registry, &hook, &events, &collector);
    const bool ok = coreRoundtrip(core, loop, timeoutMs);
    spa_hook_remove(&hook);
    pw_proxy_destroy(reinterpret_cast<pw_proxy*>(registry));
    return ok;
}

bool isMidiNode(const PwNodeRecord& node) {
    return lowerCopy(node.mediaClass).rfind("midi/", 0) == 0;
}

std::string portGroupKey(const PwPortRecord& port) {
    if (!port.group.empty()) return port.group;
    std::string key = stripDirectionSuffix(port.portName);
    if (!key.empty()) return key;
    key = port.alias;
    if (!key.empty()) return key;
    return "default";
}

std::string logicalId(uint32_t nodeId, const std::string& group) {
    return "pipewire:" + std::to_string(nodeId) + ":" + group;
}

void splitDisplayName(const PwPortRecord& port, const PwNodeRecord& node, std::string& clientName,
                      std::string& portName) {
    std::string alias = port.alias.empty() ? port.portName : port.alias;
    alias = stripDirectionSuffix(alias);
    const size_t colon = alias.find(':');
    if (colon != std::string::npos && colon > 0 && colon + 1 < alias.size()) {
        clientName = alias.substr(0, colon);
        portName = alias.substr(colon + 1);
    } else {
        portName = alias;
    }
    if (clientName.empty()) clientName = !node.description.empty() ? node.description : node.name;
    if (portName.empty()) portName = !node.name.empty() ? node.name : "MIDI";
}

// First matching global port id for a node/group/direction, or SPA_ID_INVALID.
uint32_t findTargetPort(const PwSnapshot& snapshot, uint32_t nodeId, const std::string& group,
                        const std::string& direction) {
    for (const auto& port : snapshot.ports) {
        if (port.nodeId != nodeId || port.direction != direction) continue;
        if (portGroupKey(port) == group) return port.globalId;
    }
    return SPA_ID_INVALID;
}

class PipeWireMidiTransport final : public MidiTransport {
public:
    ~PipeWireMidiTransport() override { close(); }

    bool open(const std::string& portId, std::string& error) override {
        close();

        uint32_t targetNode = 0;
        std::string targetGroup;
        if (!parsePipewirePortId(portId, targetNode, targetGroup)) {
            error = "Invalid PipeWire port id: " + portId;
            return false;
        }

        int argc = 0;
        char** argv = nullptr;
        pw_init(&argc, &argv);
        pwInited_ = true;

        loop_ = pw_main_loop_new(nullptr);
        if (loop_ == nullptr) {
            error = "Could not create the PipeWire main loop";
            close();
            return false;
        }
        context_ = pw_context_new(pw_main_loop_get_loop(loop_), nullptr, 0);
        if (context_ == nullptr) {
            error = "Could not create the PipeWire context";
            close();
            return false;
        }
        core_ = pw_context_connect(context_, nullptr, 0);
        if (core_ == nullptr) {
            error = "Could not connect to the PipeWire daemon";
            close();
            return false;
        }

        pw_loop* loop = pw_main_loop_get_loop(loop_);
        pw_loop_enter(loop);

        PwSnapshot snapshot;
        if (!collectSnapshot(core_, loop, snapshot, 1500)) {
            pw_loop_leave(loop);
            error = "Timed out querying PipeWire ports";
            close();
            return false;
        }

        const uint32_t sendPort = findTargetPort(snapshot, targetNode, targetGroup, "in");
        const uint32_t recvPort = findTargetPort(snapshot, targetNode, targetGroup, "out");
        if (sendPort == SPA_ID_INVALID) {
            pw_loop_leave(loop);
            error = "The PipeWire MIDI port has no playback side: " + portId;
            close();
            return false;
        }
        if (recvPort == SPA_ID_INVALID) {
            pw_loop_leave(loop);
            error = "The PipeWire MIDI port has no capture side: " + portId;
            close();
            return false;
        }

        std::string displayClient;
        std::string displayPort;
        for (const auto& port : snapshot.ports) {
            if (port.nodeId != targetNode || portGroupKey(port) != targetGroup) continue;
            const auto nodeIt = snapshot.nodes.find(targetNode);
            PwNodeRecord node;
            if (nodeIt != snapshot.nodes.end()) node = nodeIt->second;
            splitDisplayName(port, node, displayClient, displayPort);
            break;
        }
        clientName_ = displayClient;
        portName_ = displayPort;
        description_ = displayClient.empty() ? portId : displayClient;
        if (!displayPort.empty()) description_ += " / " + displayPort;
        description_ += " (PipeWire)";

        filter_ = pw_filter_new(core_, "BruteSeq",
                                pw_properties_new(PW_KEY_MEDIA_TYPE, "Midi", PW_KEY_MEDIA_CATEGORY, "Duplex",
                                                  PW_KEY_MEDIA_ROLE, "DSP", PW_KEY_NODE_NAME, "bruteseq-midi",
                                                  PW_KEY_NODE_DESCRIPTION, "BruteSeq MIDI", nullptr));
        if (filter_ == nullptr) {
            pw_loop_leave(loop);
            error = "Could not create the PipeWire MIDI filter";
            close();
            return false;
        }
        pw_filter_add_listener(filter_, &filterHook_, &filterEvents(), this);

#if BRUTESEQ_PW_UMP
        const char* dspFormat = "32 bit raw UMP";
#else
        const char* dspFormat = "8 bit raw midi";
#endif
        inPort_ = pw_filter_add_port(filter_, PW_DIRECTION_INPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, sizeof(PortMarker),
                                     pw_properties_new("format.dsp", dspFormat, "port.name", "input", nullptr),
                                     nullptr, 0);
        outPort_ = pw_filter_add_port(filter_, PW_DIRECTION_OUTPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, sizeof(PortMarker),
                                      pw_properties_new("format.dsp", dspFormat, "port.name", "output", nullptr),
                                      nullptr, 0);
        if (inPort_ == nullptr || outPort_ == nullptr) {
            pw_loop_leave(loop);
            error = "Could not create the PipeWire MIDI ports";
            close();
            return false;
        }

        if (pw_filter_connect(filter_, PW_FILTER_FLAG_NONE, nullptr, 0) < 0) {
            pw_loop_leave(loop);
            error = "Could not connect the PipeWire MIDI filter";
            close();
            return false;
        }

        // Wait until the filter node has a global id so links can be created.
        uint32_t ownNode = SPA_ID_INVALID;
        const auto nodeDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (std::chrono::steady_clock::now() < nodeDeadline) {
            coreRoundtrip(core_, loop, 100);
            ownNode = pw_filter_get_node_id(filter_);
            if (ownNode != SPA_ID_INVALID) break;
        }
        if (ownNode == SPA_ID_INVALID) {
            pw_loop_leave(loop);
            error = "PipeWire did not assign a node id to the MIDI filter";
            close();
            return false;
        }

        if (!createLink(ownNode, SPA_ID_INVALID, true, targetNode, sendPort) ||
            !createLink(targetNode, recvPort, false, ownNode, SPA_ID_INVALID)) {
            pw_loop_leave(loop);
            error = "Could not link the PipeWire MIDI ports";
            close();
            return false;
        }
        coreRoundtrip(core_, loop, 500);

        pw_loop_leave(loop);

        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            rxQueue_.clear();
            midiRxQueue_.clear();
            txQueue_.clear();
            rxAccum_.clear();
            rxInSysex_ = false;
            midiStatus_ = 0;
            midiMessage_.clear();
        }
        filterError_.store(false, std::memory_order_relaxed);
        error_.clear();
        open_.store(true, std::memory_order_release);
        loopThread_ = std::thread([this] { pw_main_loop_run(loop_); });
        return true;
    }

    void close() override {
        open_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            queueCv_.notify_all();
        }
        if (loopThread_.joinable()) {
            if (loop_ != nullptr) pw_main_loop_quit(loop_);
            loopThread_.join();
        }
        if (filter_ != nullptr) {
            pw_filter_destroy(filter_);
            filter_ = nullptr;
        }
        if (core_ != nullptr) {
            pw_core_disconnect(core_);
            core_ = nullptr;
        }
        if (context_ != nullptr) {
            pw_context_destroy(context_);
            context_ = nullptr;
        }
        if (loop_ != nullptr) {
            pw_main_loop_destroy(loop_);
            loop_ = nullptr;
        }
        if (pwInited_) {
            pw_deinit();
            pwInited_ = false;
        }
        linkProxies_.clear();
        inPort_ = nullptr;
        outPort_ = nullptr;
        description_.clear();
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            rxQueue_.clear();
            midiRxQueue_.clear();
            txQueue_.clear();
            rxAccum_.clear();
            rxInSysex_ = false;
            midiStatus_ = 0;
            midiMessage_.clear();
        }
    }

    bool isOpen() const override { return open_.load(std::memory_order_acquire); }

    std::string description() const override { return description_; }

    bool sendSysex(const std::vector<uint8_t>& wire) override {
        if (!isOpen() || wire.size() < 2 || wire.size() > 4096) return false;
        return queueTx(wire);
    }

    bool sendMidi(const std::vector<uint8_t>& message) override {
        if (!isOpen() || message.size() < 2 || message.size() > 3) return false;
        if (message[0] < 0x80 || message[0] >= 0xF0) return false;
        for (size_t i = 1; i < message.size(); ++i) {
            if (message[i] >= 0x80) return false;
        }
        return queueTx(message);
    }

    bool receiveSysex(std::vector<uint8_t>& wire, int timeoutMs) override {
        if (!isOpen()) return false;
        using Clock = std::chrono::steady_clock;
        const bool infinite = timeoutMs < 0;
        const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));
        std::unique_lock<std::mutex> lock(queueMutex_);
        for (;;) {
            if (!rxQueue_.empty()) {
                wire = std::move(rxQueue_.front());
                rxQueue_.pop_front();
                return true;
            }
            if (!isOpen()) return false;
            if (!infinite) {
                const auto now = Clock::now();
                if (now >= deadline) return false;
                const auto remaining =
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
                queueCv_.wait_for(lock, std::chrono::milliseconds(std::max<long long>(1, remaining)));
            } else {
                queueCv_.wait_for(lock, std::chrono::milliseconds(20));
            }
        }
    }

    bool receiveMidi(std::vector<uint8_t>& message, int timeoutMs) override {
        if (!isOpen()) return false;
        using Clock = std::chrono::steady_clock;
        const bool infinite = timeoutMs < 0;
        const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));
        std::unique_lock<std::mutex> lock(queueMutex_);
        for (;;) {
            if (!midiRxQueue_.empty()) {
                message = std::move(midiRxQueue_.front());
                midiRxQueue_.pop_front();
                return true;
            }
            if (!isOpen()) return false;
            if (!infinite) {
                const auto now = Clock::now();
                if (now >= deadline) return false;
                const auto remaining =
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
                queueCv_.wait_for(lock, std::chrono::milliseconds(std::max<long long>(1, remaining)));
            } else {
                queueCv_.wait_for(lock, std::chrono::milliseconds(20));
            }
        }
    }

private:
    struct PortMarker {
        int unused = 0;
    };

    bool queueTx(const std::vector<uint8_t>& message) {
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            txQueue_.push_back(message);
        }
        if (loop_ != nullptr) {
            pw_loop_invoke(pw_main_loop_get_loop(loop_), &PipeWireMidiTransport::onLoopTrigger, 1, nullptr, 0,
                           false, this);
        }
        return true;
    }

    static const pw_filter_events& filterEvents() {
        static const pw_filter_events events = [] {
            pw_filter_events value{};
            value.version = PW_VERSION_FILTER_EVENTS;
            value.state_changed = &PipeWireMidiTransport::onStateChanged;
            value.process = &PipeWireMidiTransport::onProcess;
            return value;
        }();
        return events;
    }

    static void onStateChanged(void* data, pw_filter_state oldState, pw_filter_state state, const char* error) {
        (void)oldState;
        auto* self = static_cast<PipeWireMidiTransport*>(data);
        if (self == nullptr) return;
        if (state == PW_FILTER_STATE_ERROR) {
            self->filterError_.store(true, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(self->queueMutex_);
            self->error_ = error != nullptr ? error : "PipeWire filter error";
        }
    }

    static int onLoopTrigger(struct spa_loop* loop, bool async, uint32_t seq, const void* data, size_t size,
                             void* userData) {
        (void)loop;
        (void)async;
        (void)seq;
        (void)data;
        (void)size;
        auto* self = static_cast<PipeWireMidiTransport*>(userData);
        if (self != nullptr && self->filter_ != nullptr) pw_filter_trigger_process(self->filter_);
        return 0;
    }

    static void onProcess(void* data, spa_io_position* position) {
        (void)position;
        auto* self = static_cast<PipeWireMidiTransport*>(data);
        if (self != nullptr) self->process();
    }

    bool createLink(uint32_t outNode, uint32_t outPort, bool outPortIsLocal, uint32_t inNode, uint32_t inPort) {
        (void)outPortIsLocal;
        const std::string outNodeText = std::to_string(outNode);
        const std::string inNodeText = std::to_string(inNode);
        pw_properties* props = pw_properties_new(PW_KEY_LINK_OUTPUT_NODE, outNodeText.c_str(),
                                                 PW_KEY_LINK_INPUT_NODE, inNodeText.c_str(),
                                                 PW_KEY_OBJECT_LINGER, "false", nullptr);
        if (props == nullptr) return false;
        if (outPort != SPA_ID_INVALID) {
            const std::string text = std::to_string(outPort);
            pw_properties_set(props, PW_KEY_LINK_OUTPUT_PORT, text.c_str());
        }
        if (inPort != SPA_ID_INVALID) {
            const std::string text = std::to_string(inPort);
            pw_properties_set(props, PW_KEY_LINK_INPUT_PORT, text.c_str());
        }
        void* proxy = pw_core_create_object(core_, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK,
                                            &props->dict, 0);
        pw_properties_free(props);
        if (proxy == nullptr) return false;
        linkProxies_.push_back(proxy);
        return true;
    }

    void feedIncoming(const uint8_t* data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            const uint8_t byte = data[i];
            if (byte == 0xF0) {
                rxInSysex_ = true;
                midiStatus_ = 0;
                midiMessage_.clear();
                rxAccum_.clear();
                rxAccum_.push_back(byte);
            } else if (rxInSysex_) {
                rxAccum_.push_back(byte);
                if (byte == 0xF7) {
                    rxInSysex_ = false;
                    if (rxAccum_.size() >= 2 && rxAccum_.size() <= 4096) {
                        std::lock_guard<std::mutex> lock(queueMutex_);
                        rxQueue_.push_back(rxAccum_);
                        queueCv_.notify_all();
                    }
                    rxAccum_.clear();
                } else if (rxAccum_.size() > 4096) {
                    rxInSysex_ = false;
                    rxAccum_.clear();
                }
            } else if (byte >= 0xF8) {
                // Real-time status byte; ignore without disturbing running status.
            } else if (byte >= 0x80) {
                if (byte < 0xF0) {
                    midiStatus_ = byte;
                    midiMessage_.clear();
                    midiMessage_.push_back(byte);
                    const uint8_t kind = byte & 0xF0;
                    if (kind == 0xC0 || kind == 0xD0) {
                        // Two-byte channel messages complete after one data byte.
                    }
                } else {
                    midiStatus_ = 0;
                    midiMessage_.clear();
                }
            } else if (midiStatus_ != 0) {
                midiMessage_.push_back(byte);
                const uint8_t kind = midiStatus_ & 0xF0;
                const size_t expected = (kind == 0xC0 || kind == 0xD0) ? 2 : 3;
                if (midiMessage_.size() >= expected) {
                    {
                        std::lock_guard<std::mutex> lock(queueMutex_);
                        midiRxQueue_.push_back(midiMessage_);
                        queueCv_.notify_all();
                    }
                    midiMessage_.clear();
                    midiMessage_.push_back(midiStatus_);
                }
            }
        }
    }

    void processIncoming() {
        if (inPort_ == nullptr) return;
        pw_buffer* buffer = pw_filter_dequeue_buffer(inPort_);
        if (buffer == nullptr) return;
        if (buffer->buffer != nullptr && buffer->buffer->n_datas > 0) {
            spa_data& data = buffer->buffer->datas[0];
            if (data.data != nullptr && data.chunk != nullptr) {
                spa_pod* pod = static_cast<spa_pod*>(
                    spa_pod_from_data(data.data, data.maxsize, data.chunk->offset, data.chunk->size));
                if (pod != nullptr && spa_pod_is_sequence(pod)) {
                    spa_pod_control* control = nullptr;
                    SPA_POD_SEQUENCE_FOREACH(reinterpret_cast<spa_pod_sequence*>(pod), control) {
                        if (control == nullptr) continue;
                        const uint8_t* body = static_cast<const uint8_t*>(SPA_POD_BODY(&control->value));
                        const size_t bodySize = SPA_POD_BODY_SIZE(&control->value);
                        if (body == nullptr || bodySize == 0) continue;
#if BRUTESEQ_PW_UMP
                        if (control->type == SPA_CONTROL_UMP) {
                            processUmp(body, bodySize);
                            continue;
                        }
#endif
                        if (control->type == SPA_CONTROL_Midi) {
                            feedIncoming(body, bodySize);
                        }
                    }
                }
            }
        }
        pw_filter_queue_buffer(inPort_, buffer);
    }

#if BRUTESEQ_PW_UMP
    void processUmp(const uint8_t* body, size_t bodySize) {
        const uint32_t* words = reinterpret_cast<const uint32_t*>(body);
        const size_t wordCount = bodySize / 4;
        size_t index = 0;
        while (index < wordCount) {
            const uint32_t word0 = words[index];
            const uint32_t messageType = word0 >> 28;
            size_t messageWords = 1;
            switch (messageType) {
                case 0x3:
                case 0xb:
                case 0xa:
                    messageWords = 2;
                    break;
                case 0x4:
                case 0xd:
                case 0xe:
                case 0xf:
                    messageWords = 4;
                    break;
                case 0xc:
                    messageWords = 3;
                    break;
                default:
                    messageWords = 1;
                    break;
            }
            if (index + messageWords > wordCount) break;
            if (messageType == 0x2) {
                // MIDI 1.0 Channel Voice UMP packet.
                const uint8_t status = static_cast<uint8_t>(((word0 >> 20) & 0x0F) << 4);
                const uint8_t channel = static_cast<uint8_t>((word0 >> 16) & 0x0F);
                const uint8_t data1 = static_cast<uint8_t>((word0 >> 8) & 0x7F);
                const uint8_t data2 = static_cast<uint8_t>(word0 & 0x7F);
                uint8_t bytes[3] = {static_cast<uint8_t>(status | channel), data1, data2};
                const size_t count = (status == 0xC0 || status == 0xD0) ? 2 : 3;
                feedIncoming(bytes, count);
            } else if (messageType == 0x3) {
                const uint32_t status = (word0 >> 20) & 0x0f;
                uint32_t byteCount = (word0 >> 16) & 0x0f;
                if (byteCount > 6) byteCount = 6;
                uint8_t bytes[8];
                size_t count = 0;
                if (status == 0 || status == 1) bytes[count++] = 0xF0;
                for (uint32_t b = 0; b < byteCount; ++b) {
                    uint32_t value = 0;
                    if (b == 0) value = (word0 >> 8) & 0x7f;
                    else if (b == 1) value = word0 & 0x7f;
                    else if (b == 2) value = (words[index + 1] >> 24) & 0x7f;
                    else if (b == 3) value = (words[index + 1] >> 16) & 0x7f;
                    else if (b == 4) value = (words[index + 1] >> 8) & 0x7f;
                    else value = words[index + 1] & 0x7f;
                    bytes[count++] = static_cast<uint8_t>(value & 0x7f);
                }
                if (status == 0 || status == 3) bytes[count++] = 0xF7;
                feedIncoming(bytes, count);
            }
            index += messageWords;
        }
    }

    void processOutgoingUmp(pw_buffer* buffer) {
        spa_data& data = buffer->buffer->datas[0];
        if (data.data == nullptr) return;
        spa_pod_builder builder;
        spa_pod_builder_init(&builder, data.data, data.maxsize);
        spa_pod_frame frame;
        spa_pod_builder_push_sequence(&builder, &frame, 0);
        data.chunk->offset = 0;
        data.chunk->stride = 1;
        data.chunk->flags = 0;

        std::deque<std::vector<uint8_t>> pending;
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            pending.swap(txQueue_);
        }
        size_t processed = 0;
        for (const auto& wire : pending) {
            if (wire.size() < 2) {
                ++processed;
                continue;
            }
            // Short channel MIDI message (note on/off, CC, ...) as a UMP MIDI 1.0
            // channel voice packet rather than a SysEx packet.
            if (wire.front() != 0xF0) {
                if (builder.state.offset + 40 + 64 > data.maxsize) break;
                const uint8_t status = wire[0];
                const uint32_t word = (0x2u << 28) | (static_cast<uint32_t>((status >> 4) & 0x0F) << 20) |
                                      (static_cast<uint32_t>(status & 0x0F) << 16) |
                                      (static_cast<uint32_t>(wire.size() > 1 ? wire[1] & 0x7F : 0) << 8) |
                                      static_cast<uint32_t>(wire.size() > 2 ? wire[2] & 0x7F : 0);
                spa_pod_builder_control(&builder, 0, SPA_CONTROL_UMP);
                spa_pod_builder_bytes(&builder, &word, sizeof(word));
                ++processed;
                continue;
            }
            const size_t payloadBytes = wire.size() - 2;
            const size_t packetCount = payloadBytes == 0 ? 1 : (payloadBytes + 5) / 6;
            if (builder.state.offset + packetCount * 40 + 64 > data.maxsize) break;
            size_t payloadPos = 0;
            for (size_t packet = 0; packet < packetCount; ++packet) {
                const size_t remaining = payloadBytes - payloadPos;
                const size_t count = std::min<size_t>(6, remaining);
                uint32_t status = 0;  // complete
                if (packetCount > 1) {
                    if (packet == 0) status = 1;  // start
                    else if (packet + 1 == packetCount) status = 3;  // end
                    else status = 2;  // continue
                }
                uint8_t bytes[6] = {0, 0, 0, 0, 0, 0};
                for (size_t i = 0; i < count; ++i) bytes[i] = wire[1 + payloadPos + i] & 0x7f;
                payloadPos += count;
                uint32_t words[2];
                words[0] = (0x3u << 28) | (status << 20) | (static_cast<uint32_t>(count) << 16) |
                           (static_cast<uint32_t>(bytes[0]) << 8) | bytes[1];
                words[1] = (static_cast<uint32_t>(bytes[2]) << 24) |
                           (static_cast<uint32_t>(bytes[3]) << 16) |
                           (static_cast<uint32_t>(bytes[4]) << 8) | bytes[5];
                spa_pod_builder_control(&builder, 0, SPA_CONTROL_UMP);
                spa_pod_builder_bytes(&builder, words, sizeof(words));
            }
            ++processed;
        }
        spa_pod_builder_pop(&builder, &frame);
        data.chunk->size = builder.state.offset;

        if (processed < pending.size()) {
            std::lock_guard<std::mutex> lock(queueMutex_);
            for (size_t i = processed; i < pending.size(); ++i) {
                txQueue_.push_back(std::move(pending[i]));
            }
        }
    }
#else
    void processOutgoingLegacy(pw_buffer* buffer) {
        spa_data& data = buffer->buffer->datas[0];
        if (data.data == nullptr) return;
        spa_pod_builder builder;
        spa_pod_builder_init(&builder, data.data, data.maxsize);
        spa_pod_frame frame;
        spa_pod_builder_push_sequence(&builder, &frame, 0);
        data.chunk->offset = 0;
        data.chunk->stride = 1;
        data.chunk->flags = 0;

        std::deque<std::vector<uint8_t>> pending;
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            pending.swap(txQueue_);
        }
        size_t processed = 0;
        for (const auto& wire : pending) {
            if (builder.state.offset + wire.size() + 64 > data.maxsize) break;
            spa_pod_builder_control(&builder, 0, SPA_CONTROL_Midi);
            spa_pod_builder_bytes(&builder, wire.data(), wire.size());
            ++processed;
        }
        spa_pod_builder_pop(&builder, &frame);
        data.chunk->size = builder.state.offset;

        if (processed < pending.size()) {
            std::lock_guard<std::mutex> lock(queueMutex_);
            for (size_t i = processed; i < pending.size(); ++i) {
                txQueue_.push_back(std::move(pending[i]));
            }
        }
    }
#endif

    void processOutgoing() {
        if (outPort_ == nullptr) return;
        pw_buffer* buffer = pw_filter_dequeue_buffer(outPort_);
        if (buffer == nullptr) return;
        if (buffer->buffer != nullptr && buffer->buffer->n_datas > 0) {
#if BRUTESEQ_PW_UMP
            processOutgoingUmp(buffer);
#else
            processOutgoingLegacy(buffer);
#endif
        }
        pw_filter_queue_buffer(outPort_, buffer);
    }

    void process() {
        if (!isOpen()) return;
        processIncoming();
        processOutgoing();
    }

    pw_main_loop* loop_ = nullptr;
    pw_context* context_ = nullptr;
    pw_core* core_ = nullptr;
    pw_filter* filter_ = nullptr;
    spa_hook filterHook_{};
    void* inPort_ = nullptr;
    void* outPort_ = nullptr;
    std::thread loopThread_;
    std::vector<void*> linkProxies_;
    bool pwInited_ = false;
    std::atomic<bool> open_{false};
    std::atomic<bool> filterError_{false};

    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<std::vector<uint8_t>> rxQueue_;
    std::deque<std::vector<uint8_t>> midiRxQueue_;
    std::deque<std::vector<uint8_t>> txQueue_;
    std::vector<uint8_t> rxAccum_;
    bool rxInSysex_ = false;
    uint8_t midiStatus_ = 0;
    std::vector<uint8_t> midiMessage_;

    std::string clientName_;
    std::string portName_;
    std::string description_;
    std::string error_;
};

}  // namespace

std::vector<MidiPortInfo> listPipewireMidiPorts() {
    std::vector<MidiPortInfo> result;
    int argc = 0;
    char** argv = nullptr;
    pw_init(&argc, &argv);

    pw_main_loop* loop = pw_main_loop_new(nullptr);
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    do {
        if (loop == nullptr) break;
        context = pw_context_new(pw_main_loop_get_loop(loop), nullptr, 0);
        if (context == nullptr) break;
        core = pw_context_connect(context, nullptr, 0);
        if (core == nullptr) break;

        pw_loop* rawLoop = pw_main_loop_get_loop(loop);
        pw_loop_enter(rawLoop);
        PwSnapshot snapshot;
        const bool ok = collectSnapshot(core, rawLoop, snapshot, 1000);
        pw_loop_leave(rawLoop);
        if (!ok) break;

        struct Group {
            MidiPortInfo info;
            std::string group;
            uint32_t nodeId = 0;
        };
        std::map<std::string, Group> groups;

        for (const auto& port : snapshot.ports) {
            const auto nodeIt = snapshot.nodes.find(port.nodeId);
            if (nodeIt == snapshot.nodes.end()) continue;
            const PwNodeRecord& node = nodeIt->second;
            const bool midiPort = lowerCopy(port.formatDsp).find("midi") != std::string::npos ||
                                  lowerCopy(port.formatDsp).find("ump") != std::string::npos;
            if (!isMidiNode(node) && !midiPort) continue;
            if (lowerCopy(node.name).find("bruteseq") != std::string::npos) continue;

            const std::string group = portGroupKey(port);
            const std::string key = std::to_string(port.nodeId) + "|" + group;
            auto& entry = groups[key];
            if (entry.info.id.empty()) {
                entry.group = group;
                entry.nodeId = port.nodeId;
                entry.info.id = logicalId(port.nodeId, group);
                entry.info.isPipewire = true;
                entry.info.clientName = node.description.empty() ? node.name : node.description;
                splitDisplayName(port, node, entry.info.clientName, entry.info.portName);
                const std::string haystack =
                    lowerCopy(entry.info.clientName + " " + entry.info.portName + " " + node.name + " " +
                              node.description);
                entry.info.isMicroBrute = haystack.find("microbrute") != std::string::npos ||
                                          haystack.find("arturia") != std::string::npos;
            }
        }

        for (auto& [key, entry] : groups) {
            (void)key;
            result.push_back(std::move(entry.info));
        }
    } while (false);

    if (core != nullptr) pw_core_disconnect(core);
    if (context != nullptr) pw_context_destroy(context);
    if (loop != nullptr) pw_main_loop_destroy(loop);
    pw_deinit();

    std::sort(result.begin(), result.end(), [](const MidiPortInfo& a, const MidiPortInfo& b) {
        if (a.isMicroBrute != b.isMicroBrute) return a.isMicroBrute;
        if (a.clientName != b.clientName) return a.clientName < b.clientName;
        if (a.portName != b.portName) return a.portName < b.portName;
        return a.id < b.id;
    });
    return result;
}

bool pipewireSupportAvailable() {
    return true;
}

std::unique_ptr<MidiTransport> makePipewireTransport() {
    return std::make_unique<PipeWireMidiTransport>();
}

}  // namespace mb

#else  // !BRUTESEQ_HAVE_PIPEWIRE

namespace mb {

namespace {

class UnavailablePipeWireTransport final : public MidiTransport {
public:
    bool open(const std::string&, std::string& error) override {
        error = "PipeWire support is not available in this build (install libpipewire-0.3-dev and rebuild)";
        return false;
    }
    void close() override {}
    bool isOpen() const override { return false; }
    bool sendSysex(const std::vector<uint8_t>&) override { return false; }
    bool sendMidi(const std::vector<uint8_t>&) override { return false; }
    bool receiveSysex(std::vector<uint8_t>&, int) override { return false; }
    bool receiveMidi(std::vector<uint8_t>&, int) override { return false; }
    std::string description() const override { return "PipeWire (unavailable)"; }
};

}  // namespace

std::vector<MidiPortInfo> listPipewireMidiPorts() {
    return {};
}

bool pipewireSupportAvailable() {
    return false;
}

std::unique_ptr<MidiTransport> makePipewireTransport() {
    return std::make_unique<UnavailablePipeWireTransport>();
}

}  // namespace mb

#endif
