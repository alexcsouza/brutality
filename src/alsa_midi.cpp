#include "midi_transport.h"

#include <alsa/asoundlib.h>
#include <poll.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <thread>

namespace mb {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool parsePortId(const std::string& id, int& client, int& port) {
    return std::sscanf(id.c_str(), "alsa:%d:%d", &client, &port) == 2 && client >= 0 && port >= 0;
}

class AlsaMidiTransport final : public MidiTransport {
public:
    ~AlsaMidiTransport() override { close(); }

    bool open(const std::string& portId, std::string& error) override {
        close();
        if (!parsePortId(portId, dstClient_, dstPort_)) {
            error = "Invalid ALSA port id: " + portId;
            return false;
        }

        int err = snd_seq_open(&seq_, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK);
        if (err < 0) {
            seq_ = nullptr;
            error = std::string("Could not open the ALSA sequencer: ") + snd_strerror(err);
            return false;
        }
        snd_seq_set_client_name(seq_, "Brutality");

        const unsigned int caps = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_READ |
                                  SND_SEQ_PORT_CAP_SUBS_WRITE | SND_SEQ_PORT_CAP_DUPLEX;
        const unsigned int type = SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION;
        ourPort_ = snd_seq_create_simple_port(seq_, "Sequencer", caps, type);
        if (ourPort_ < 0) {
            error = std::string("Could not create ALSA port: ") + snd_strerror(ourPort_);
            close();
            return false;
        }

        err = snd_seq_connect_to(seq_, ourPort_, dstClient_, dstPort_);
        if (err < 0) {
            error = "Could not subscribe to the MIDI port: " + std::string(snd_strerror(err));
            close();
            return false;
        }
        err = snd_seq_connect_from(seq_, ourPort_, dstClient_, dstPort_);
        if (err < 0) {
            error = "Could not subscribe to replies from the MIDI port: " + std::string(snd_strerror(err));
            close();
            return false;
        }

        char name[128] = {0};
        snd_seq_client_info_t* cinfo;
        snd_seq_client_info_alloca(&cinfo);
        snd_seq_client_info_set_client(cinfo, dstClient_);
        if (snd_seq_query_next_client(seq_, cinfo) >= 0) {
            snprintf(name, sizeof(name), "%s", snd_seq_client_info_get_name(cinfo));
        }
        snd_seq_port_info_t* pinfo;
        snd_seq_port_info_alloca(&pinfo);
        if (snd_seq_get_any_port_info(seq_, dstClient_, dstPort_, pinfo) >= 0) {
            portName_ = snd_seq_port_info_get_name(pinfo);
        }
        clientName_ = name;
        description_ = clientName_.empty() ? portId : clientName_;
        if (!portName_.empty()) description_ += " / " + portName_;
        return true;
    }

    void close() override {
        if (seq_ != nullptr) {
            snd_seq_close(seq_);
            seq_ = nullptr;
        }
        ourPort_ = -1;
        dstClient_ = -1;
        dstPort_ = -1;
        rxQueue_.clear();
        midiRxQueue_.clear();
        description_.clear();
    }

    bool isOpen() const override { return seq_ != nullptr; }

    std::string description() const override { return description_; }

    bool sendSysex(const std::vector<uint8_t>& wire) override {
        if (seq_ == nullptr || wire.size() < 2 || wire.size() > 4096) return false;
        snd_seq_event_t ev;
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, ourPort_);
        snd_seq_ev_set_dest(&ev, dstClient_, dstPort_);
        // The ALSA API copies the payload into the event's variable-length storage.
        snd_seq_ev_set_sysex(&ev, static_cast<unsigned int>(wire.size()),
                             const_cast<uint8_t*>(wire.data()));
        return outputDirect(&ev);
    }

    bool sendMidi(const std::vector<uint8_t>& message) override {
        if (seq_ == nullptr || message.size() < 2 || message.size() > 3) return false;
        const uint8_t status = message[0];
        if (status < 0x80 || status >= 0xF0) return false;
        for (size_t i = 1; i < message.size(); ++i) {
            if (message[i] >= 0x80) return false;
        }
        const uint8_t channel = status & 0x0F;
        const uint8_t kind = status & 0xF0;

        snd_seq_event_t ev;
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, ourPort_);
        snd_seq_ev_set_dest(&ev, dstClient_, dstPort_);

        switch (kind) {
            case 0x80:
                if (message.size() != 3) return false;
                snd_seq_ev_set_noteoff(&ev, channel, message[1], message[2]);
                break;
            case 0x90:
                if (message.size() != 3) return false;
                snd_seq_ev_set_noteon(&ev, channel, message[1], message[2]);
                break;
            case 0xA0:
                if (message.size() != 3) return false;
                snd_seq_ev_set_keypress(&ev, channel, message[1], message[2]);
                break;
            case 0xB0:
                if (message.size() != 3) return false;
                snd_seq_ev_set_controller(&ev, channel, message[1], message[2]);
                break;
            case 0xC0:
                if (message.size() != 2) return false;
                snd_seq_ev_set_pgmchange(&ev, channel, message[1]);
                break;
            case 0xD0:
                if (message.size() != 2) return false;
                snd_seq_ev_set_chanpress(&ev, channel, message[1]);
                break;
            case 0xE0: {
                if (message.size() != 3) return false;
                const int value = ((message[2] << 7) | message[1]) - 8192;
                snd_seq_ev_set_pitchbend(&ev, channel, value);
                break;
            }
            default:
                return false;
        }
        return outputDirect(&ev);
    }

    bool receiveSysex(std::vector<uint8_t>& wire, int timeoutMs) override {
        if (seq_ == nullptr) return false;
        using Clock = std::chrono::steady_clock;
        const bool infinite = timeoutMs < 0;
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));

        for (;;) {
            if (!rxQueue_.empty()) {
                wire = std::move(rxQueue_.front());
                rxQueue_.pop_front();
                return true;
            }
            if (drainEvents()) continue;
            if (!infinite && Clock::now() >= deadline) return false;

            int waitMs = -1;
            if (!infinite) {
                auto remaining =
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
                waitMs = static_cast<int>(std::max<long long>(0, remaining));
            }
            pollfd pfds[4]{};
            const int count = snd_seq_poll_descriptors(seq_, pfds, 4, POLLIN);
            if (count <= 0) {
                if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(std::min(waitMs, 5)));
                continue;
            }
            int pr = poll(pfds, static_cast<nfds_t>(count), waitMs);
            if (pr < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (pr > 0) drainEvents();
        }
    }

    bool receiveMidi(std::vector<uint8_t>& message, int timeoutMs) override {
        if (seq_ == nullptr) return false;
        using Clock = std::chrono::steady_clock;
        const bool infinite = timeoutMs < 0;
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));

        for (;;) {
            drainEvents();
            if (!midiRxQueue_.empty()) {
                message = std::move(midiRxQueue_.front());
                midiRxQueue_.pop_front();
                return true;
            }
            if (!infinite && Clock::now() >= deadline) return false;
            int waitMs = -1;
            if (!infinite) {
                auto remaining =
                    std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
                waitMs = static_cast<int>(std::max<long long>(0, remaining));
            }
            if (waitMs == 0) return false;
            pollfd pfds[4]{};
            const int count = snd_seq_poll_descriptors(seq_, pfds, 4, POLLIN);
            if (count <= 0) {
                if (waitMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(std::min(waitMs, 5)));
                continue;
            }
            int pr = poll(pfds, static_cast<nfds_t>(count), waitMs);
            if (pr < 0) {
                if (errno == EINTR) continue;
                return false;
            }
        }
    }

private:
    bool outputDirect(snd_seq_event_t* ev) {
        // Deliver immediately instead of enqueueing on a scheduled queue. Without
        // this the event keeps queue 0, which usually does not exist, and the
        // kernel rejects every write.
        snd_seq_ev_set_direct(ev);
        // The sequencer is opened non-blocking, so retry briefly when the kernel
        // output buffer is temporarily full.
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(250);
        for (;;) {
            int err = snd_seq_event_output_direct(seq_, ev);
            if (err >= 0) return true;
            if (err != -EAGAIN || Clock::now() >= deadline) return false;
            pollfd pfds[4]{};
            const int count = snd_seq_poll_descriptors(seq_, pfds, 4, POLLOUT);
            if (count > 0) {
                poll(pfds, static_cast<nfds_t>(count), 5);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }

    // Reads every queued sequencer event into rxQueue_ / midiRxQueue_. Returns
    // true if at least one SysEx message is available.
    bool drainEvents() {
        bool gotSysex = false;
        for (;;) {
            snd_seq_event_t* ev = nullptr;
            int err = snd_seq_event_input(seq_, &ev);
            if (err < 0 || ev == nullptr) break;
            if (ev->type == SND_SEQ_EVENT_SYSEX) {
                const unsigned int len = ev->data.ext.len;
                const auto* bytes = static_cast<const uint8_t*>(ev->data.ext.ptr);
                if (bytes != nullptr && len >= 2) {
                    rxQueue_.emplace_back(bytes, bytes + len);
                    gotSysex = true;
                }
                continue;
            }
            if (ev->type == SND_SEQ_EVENT_NOTEON || ev->type == SND_SEQ_EVENT_NOTEOFF ||
                ev->type == SND_SEQ_EVENT_KEYPRESS || ev->type == SND_SEQ_EVENT_CONTROLLER ||
                ev->type == SND_SEQ_EVENT_PGMCHANGE || ev->type == SND_SEQ_EVENT_CHANPRESS) {
                const uint8_t channel = static_cast<uint8_t>(ev->data.note.channel & 0x0F);
                uint8_t status = 0;
                std::vector<uint8_t> msg;
                switch (ev->type) {
                    case SND_SEQ_EVENT_NOTEON:
                        status = static_cast<uint8_t>(0x90 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.note.note & 0x7F),
                               static_cast<uint8_t>(ev->data.note.velocity & 0x7F)};
                        break;
                    case SND_SEQ_EVENT_NOTEOFF:
                        status = static_cast<uint8_t>(0x80 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.note.note & 0x7F),
                               static_cast<uint8_t>(ev->data.note.velocity & 0x7F)};
                        break;
                    case SND_SEQ_EVENT_KEYPRESS:
                        status = static_cast<uint8_t>(0xA0 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.note.note & 0x7F),
                               static_cast<uint8_t>(ev->data.note.velocity & 0x7F)};
                        break;
                    case SND_SEQ_EVENT_CONTROLLER:
                        status = static_cast<uint8_t>(0xB0 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.control.param & 0x7F),
                               static_cast<uint8_t>(ev->data.control.value & 0x7F)};
                        break;
                    case SND_SEQ_EVENT_PGMCHANGE:
                        status = static_cast<uint8_t>(0xC0 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.control.value & 0x7F)};
                        break;
                    case SND_SEQ_EVENT_CHANPRESS:
                        status = static_cast<uint8_t>(0xD0 | channel);
                        msg = {status, static_cast<uint8_t>(ev->data.control.value & 0x7F)};
                        break;
                    default:
                        break;
                }
                if (!msg.empty()) midiRxQueue_.push_back(std::move(msg));
            }
            // Other events (clock, active sensing, ...) are intentionally ignored.
        }
        return gotSysex;
    }

    snd_seq_t* seq_ = nullptr;
    int ourPort_ = -1;
    int dstClient_ = -1;
    int dstPort_ = -1;
    std::string clientName_;
    std::string portName_;
    std::string description_;
    std::deque<std::vector<uint8_t>> rxQueue_;
    std::deque<std::vector<uint8_t>> midiRxQueue_;
};

}  // namespace

std::vector<MidiPortInfo> listAlsaMidiPorts() {
    std::vector<MidiPortInfo> ports;
    snd_seq_t* seq = nullptr;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0 || seq == nullptr) {
        return ports;
    }
    const int ownClient = snd_seq_client_id(seq);

    snd_seq_client_info_t* cinfo;
    snd_seq_port_info_t* pinfo;
    snd_seq_client_info_alloca(&cinfo);
    snd_seq_port_info_alloca(&pinfo);
    snd_seq_client_info_set_client(cinfo, -1);
    while (snd_seq_query_next_client(seq, cinfo) >= 0) {
        const int client = snd_seq_client_info_get_client(cinfo);
        if (client == 0 || client == ownClient) continue;  // 0 = ALSA system timer/announce
        const char* cname = snd_seq_client_info_get_name(cinfo);
        const std::string clientName = cname != nullptr ? cname : "";

        snd_seq_port_info_set_client(pinfo, client);
        snd_seq_port_info_set_port(pinfo, -1);
        while (snd_seq_query_next_port(seq, pinfo) >= 0) {
            const unsigned int caps = snd_seq_port_info_get_capability(pinfo);
            const unsigned int type = snd_seq_port_info_get_type(pinfo);
            if ((caps & SND_SEQ_PORT_CAP_NO_EXPORT) != 0) continue;
            // We need a port we can send to and receive from.
            const bool canSend = (caps & SND_SEQ_PORT_CAP_READ) != 0 && (caps & SND_SEQ_PORT_CAP_SUBS_READ) != 0;
            const bool canReceive = (caps & SND_SEQ_PORT_CAP_WRITE) != 0 && (caps & SND_SEQ_PORT_CAP_SUBS_WRITE) != 0;
            if (!canSend || !canReceive) continue;
            if ((type & SND_SEQ_PORT_TYPE_MIDI_GENERIC) == 0) continue;

            const char* pname = snd_seq_port_info_get_name(pinfo);
            const std::string portName = pname != nullptr ? pname : "";
            if (portName.empty() || portName == "Timer") continue;
            const std::string haystack = lower(clientName + " " + portName);
            const bool isMicroBrute = haystack.find("microbrute") != std::string::npos ||
                                      haystack.find("arturia") != std::string::npos;

            MidiPortInfo info;
            info.client = client;
            info.port = snd_seq_port_info_get_port(pinfo);
            info.id = "alsa:" + std::to_string(info.client) + ":" + std::to_string(info.port);
            info.clientName = clientName;
            info.portName = portName;
            info.isMicroBrute = isMicroBrute;
            ports.push_back(std::move(info));
        }
    }
    snd_seq_close(seq);

    std::sort(ports.begin(), ports.end(), [](const MidiPortInfo& a, const MidiPortInfo& b) {
        if (a.isMicroBrute != b.isMicroBrute) return a.isMicroBrute;
        if (a.clientName != b.clientName) return a.clientName < b.clientName;
        if (a.client != b.client) return a.client < b.client;
        return a.port < b.port;
    });
    return ports;
}

std::string portLabel(const MidiPortInfo& port) {
    if (port.isDemo) return "Virtual MicroBrute  (Demo)";
    std::string label = port.portName.empty() ? port.clientName : port.portName;
    if (!port.clientName.empty() && label.find(port.clientName) == std::string::npos) {
        label = port.clientName + " / " + label;
    }
    if (port.isPipewire) return label + "  (PipeWire)";
    return label + "  (" + std::to_string(port.client) + ":" + std::to_string(port.port) + ")";
}

std::unique_ptr<MidiTransport> makeAlsaTransport() {
    return std::make_unique<AlsaMidiTransport>();
}

std::unique_ptr<MidiTransport> makeTransport(const std::string& portId) {
    if (portId.rfind("demo:", 0) == 0) return makeMockTransport();
    if (portId.rfind("pipewire:", 0) == 0) return makePipewireTransport();
    return makeAlsaTransport();
}

}  // namespace mb
