// Brutality — core unit and integration tests (no GUI required).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "midi_engine.h"
#include "midi_transport.h"
#include "protocol.h"
#include "sequence.h"

using namespace mb;

namespace {

int gChecks = 0;
int gFailures = 0;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        ++gChecks;                                                                                 \
        if (!(condition)) {                                                                        \
            ++gFailures;                                                                           \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " << #condition << "\n";     \
        }                                                                                          \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                 \
    do {                                                                                           \
        ++gChecks;                                                                                 \
        const auto& a_ = (actual);                                                                 \
        const auto& e_ = (expected);                                                               \
        if (!(a_ == e_)) {                                                                         \
            ++gFailures;                                                                           \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " << #actual << " != "       \
                      << #expected << "\n";                                                        \
        }                                                                                          \
    } while (0)

std::vector<uint8_t> hex(const std::string& text) {
    std::vector<uint8_t> out;
    unsigned value = 0;
    int count = 0;
    for (char c : text) {
        if (c == ' ' || c == '\n' || c == '\t') continue;
        value <<= 4;
        if (c >= '0' && c <= '9') value |= static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned>(c - 'A' + 10);
        ++count;
        if (count == 2) {
            out.push_back(static_cast<uint8_t>(value));
            value = 0;
            count = 0;
        }
    }
    return out;
}

void expectWire(const std::vector<uint8_t>& actual, const std::string& expectedHex, int line) {
    ++gChecks;
    const auto expected = hex(expectedHex);
    if (actual != expected) {
        ++gFailures;
        std::cerr << "FAIL line " << line << ": wire mismatch\n  actual:   " << sysex::hexString(actual)
                  << "\n  expected: " << sysex::hexString(expected) << "\n";
    }
}

#define CHECK_WIRE(actual, expected) expectWire((actual), (expected), __LINE__)

struct EngineHarness {
    MidiEngine engine;

    OpResult run(Command command, int timeoutMs = 6000) {
        engine.enqueue(std::move(command));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            OpResult result;
            if (engine.pollResult(result)) return result;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        std::cerr << "FAIL: engine operation timed out\n";
        ++gFailures;
        return {};
    }

    OpResult connectDemo(const std::string& id = kDemoPortId) {
        Command cmd;
        cmd.kind = OpKind::Connect;
        cmd.portId = id;
        cmd.portLabel = "Virtual MicroBrute (Demo)";
        return run(cmd);
    }

    OpResult readAll() {
        Command cmd;
        cmd.kind = OpKind::ReadAll;
        return run(cmd);
    }

    OpResult readSettings() {
        Command cmd;
        cmd.kind = OpKind::ReadSettings;
        return run(cmd);
    }

    OpResult writeSequences(const Project& project, std::vector<int> slots) {
        Command cmd;
        cmd.kind = OpKind::WriteSequences;
        cmd.project = project;
        cmd.slots = std::move(slots);
        return run(cmd);
    }

    OpResult writeSetting(uint8_t param, uint8_t value) {
        Command cmd;
        cmd.kind = OpKind::WriteSetting;
        cmd.param = param;
        cmd.value = value;
        return run(cmd);
    }
};

void testNoteNames() {
    CHECK_EQ(noteName(60), std::string("C4"));
    CHECK_EQ(noteName(61), std::string("C#4"));
    CHECK_EQ(noteName(69), std::string("A4"));
    CHECK_EQ(noteName(21), std::string("A0"));
    CHECK_EQ(noteName(36), std::string("C2"));
    CHECK_EQ(noteName(126), std::string("F#9"));
    CHECK_EQ(std::string(pitchClassName(70)), std::string("A#"));
    CHECK_EQ(defaultSequenceName(0), std::string("Sequence 01"));
    CHECK_EQ(defaultSequenceName(7), std::string("Sequence 08"));
    Sequence named;
    CHECK_EQ(sequenceDisplayName(named, 2), std::string("Sequence 03"));
    named.name = "Bassline";
    CHECK_EQ(sequenceDisplayName(named, 2), std::string("Bassline"));
}

void testSequenceEditing() {
    Sequence seq;
    CHECK(seq.empty());
    CHECK_EQ(seq.length, 0);
    CHECK_EQ(seq.noteCount(), 0);

    seq.setNote(4, 60);
    CHECK_EQ(seq.length, 5);
    CHECK(seq.isRestAt(0));
    CHECK(seq.isRestAt(3));
    CHECK(seq.isNoteAt(4));
    CHECK_EQ(seq.noteCount(), 1);
    CHECK_EQ(seq.restCount(), 4);
    CHECK_EQ(static_cast<int>(*seq.lowestNote()), 60);

    seq.setNote(2, 48);
    CHECK_EQ(static_cast<int>(*seq.lowestNote()), 48);
    CHECK_EQ(static_cast<int>(*seq.highestNote()), 60);

    seq.setRest(4);
    CHECK(seq.isRestAt(4));
    CHECK_EQ(seq.length, 5);

    seq.setLength(2);
    CHECK_EQ(seq.length, 2);
    CHECK(seq.isRestAt(2));
    seq.setLength(6);
    CHECK_EQ(seq.length, 6);
    CHECK(seq.isRestAt(4));  // truncated notes do not come back
    CHECK_EQ(seq.noteCount(), 0);  // note at step 2 was cut off by the shrink

    seq.setNote(13, 48);
    seq.setNote(15, 72);
    CHECK_EQ(seq.length, 16);
    CHECK_EQ(seq.noteCount(), 2);
    seq.reverse();
    CHECK(seq.isRestAt(15));
    CHECK_EQ(static_cast<int>(seq.at(0)), 72);
    CHECK_EQ(static_cast<int>(seq.at(2)), 48);
    seq.reverse();
    seq.rotateLeft();
    CHECK(seq.isRestAt(0));
    CHECK_EQ(static_cast<int>(seq.at(12)), 48);
    CHECK_EQ(static_cast<int>(seq.at(14)), 72);

    // Transposition checks bounds atomically.
    Sequence bounds;
    bounds.setNote(0, 126);
    bounds.setNote(1, 60);
    const Sequence before = bounds;
    CHECK(!bounds.transpose(1));
    CHECK(bounds == before);
    CHECK(bounds.transpose(-52));
    CHECK_EQ(static_cast<int>(bounds.at(0)), 74);
    CHECK_EQ(static_cast<int>(bounds.at(1)), 8);
    CHECK(!bounds.transpose(-8));
}

void testFileFormat() {
    Project project{};
    project[0].setNote(0, 36);
    project[0].setRest(1);
    project[0].setNote(2, 48);
    project[3].setNote(0, 127 - 1 > kMaxNote ? kMaxNote : 126);
    project[3].setRest(1);
    project[7].setLength(64);
    project[7].setNote(63, 21);

    const std::string text = serializeProject(project);
    // Eight CRLF-terminated lines, x for rests.
    CHECK_EQ(std::count(text.begin(), text.end(), '\n'), 8);
    CHECK(text.find("1: 36 x 48\r\n") == 0);
    CHECK(text.find("8: ") != std::string::npos);
    CHECK(text.find("\r\n\r\n") == std::string::npos);

    const ParseResult parsed = parseProject(text);
    CHECK(parsed.ok);
    CHECK(parsed.project == project);
    CHECK_EQ(parsed.project[3].at(0), 126);
    CHECK_EQ(parsed.project[7].length, 64);

    // Flexible input: LF endings, missing sequences, shuffled order, continuation line, 127/0 aliases.
    const std::string messy =
        "\xEF\xBB\xBF"
        "3: 60 x 62\n"
        "  64 65\n"
        "1: 36 38 0 99 99\n"
        "x\n";
    const ParseResult flexible = parseProject(messy);
    CHECK(flexible.ok);
    CHECK_EQ(flexible.project[2].length, 5);
    CHECK_EQ(static_cast<int>(flexible.project[2].at(4)), 65);
    CHECK_EQ(flexible.project[0].length, 2);  // zero stops the sequence
    CHECK_EQ(flexible.project[1].length, 0);

    // Optional sequence-name metadata comments round-trip and are ignored by
    // projects that do not use them.
    {
        Project named{};
        named[0].name = "Bassline";
        named[0].setNote(0, 36);
        named[2].name = "Lead";
        named[2].setNote(0, 60);
        const std::string namedText = serializeProject(named);
        CHECK(namedText.find("# name 1: Bassline\r\n1: 36\r\n") != std::string::npos);
        CHECK_EQ(std::count(namedText.begin(), namedText.end(), '\n'), 10);
        const ParseResult namedParsed = parseProject(namedText);
        CHECK(namedParsed.ok);
        CHECK_EQ(namedParsed.project[0].name, std::string("Bassline"));
        CHECK_EQ(namedParsed.project[2].name, std::string("Lead"));
        CHECK_EQ(static_cast<int>(namedParsed.project[2].at(0)), 60);
        const ParseResult comments = parseProject("# comment\n# name 2: Arp\n2: 60\n");
        CHECK(comments.ok);
        CHECK_EQ(comments.project[1].name, std::string("Arp"));
        CHECK_EQ(static_cast<int>(comments.project[1].at(0)), 60);
        CHECK(!parseProject("# only a comment\n").ok);
    }

    // Errors.
    CHECK(!parseProject("").ok);
    CHECK(!parseProject("hello 1 2 3").ok);
    CHECK(!parseProject("1: 60 nope 62").ok);
    CHECK(!parseProject("9: 60").ok);
    CHECK(!parseProject("1: 60\n1: 62").ok);
    std::string tooLong = "1:";
    for (int i = 0; i < 65; ++i) tooLong += " 60";
    CHECK(!parseProject(tooLong).ok);
    CHECK(!parseProject("1: 200").ok);
    CHECK(!parseProject("1: -3").ok);
}

void testProtocolMessages() {
    CHECK_WIRE(sysex::identityRequest(), "F0 7E 7F 06 01 F7");

    const auto ident = hex("F0 7E 01 06 02 00 20 6B 04 00 02 01 01 00 03 02 F7");
    std::string version;
    CHECK(sysex::parseIdentityReply(ident, version));
    CHECK_EQ(version, std::string("1.0.3.2"));
    CHECK(!sysex::parseIdentityReply(hex("F0 7E 01 06 02 00 20 6B 04 00 03 01 01 00 03 02 F7"), version));

    CHECK_WIRE(sysex::getSequenceRequest(2, 0, 0), "F0 00 20 6B 05 01 00 03 3B 02 00 20 F7");
    CHECK_WIRE(sysex::getSequenceRequest(6, 0x20, 0x17), "F0 00 20 6B 05 01 17 03 3B 06 20 20 F7");

    std::vector<uint8_t> steps(32, 0);
    steps[0] = 36;
    steps[1] = kRest;
    steps[2] = 48;
    const auto set = sysex::setSequenceMessage(1, 0, steps.data(), 3, 0x47);
    CHECK_EQ(set.size(), sysex::kSequenceMessageSize);
    std::vector<uint8_t> expectedSet(45, 0);
    const std::vector<uint8_t> expectedPrefix = hex("F0 00 20 6B 05 01 47 23 3A 01 00 03 24 7F 30");
    std::copy(expectedPrefix.begin(), expectedPrefix.end(), expectedSet.begin());
    expectedSet[44] = 0xF7;
    CHECK(set == expectedSet);
    std::array<uint8_t, 32> decoded{};
    uint8_t count = 0;
    CHECK(sysex::parseSequenceMessage(set, 0x47, 1, 0, decoded, count));
    CHECK_EQ(static_cast<int>(count), 3);
    CHECK_EQ(static_cast<int>(decoded[0]), 36);
    CHECK_EQ(static_cast<int>(decoded[1]), 127);
    CHECK_EQ(static_cast<int>(decoded[2]), 48);
    CHECK_EQ(static_cast<int>(decoded[3]), 0);
    CHECK(!sysex::parseSequenceMessage(set, 0x46, 1, 0, decoded, count));
    CHECK(!sysex::parseSequenceMessage(set, 0x47, 2, 0, decoded, count));
    CHECK(!sysex::parseSequenceMessage(set, 0x47, 1, 32, decoded, count));

    CHECK_WIRE(sysex::getParameterRequest(0x38, 0x05), "F0 00 20 6B 05 01 05 00 39 F7");
    CHECK_WIRE(sysex::setParameterMessage(0x38, 32, 0x06), "F0 00 20 6B 05 01 06 01 38 20 F7");
    uint8_t value = 0;
    const auto reply = hex("F0 00 20 6B 05 01 05 01 38 10 00 00 00 00 00 00 F7");
    CHECK(sysex::parseParameterReply(reply, 0x05, 0x38, value));
    CHECK_EQ(static_cast<int>(value), 16);
    CHECK(!sysex::parseParameterReply(reply, 0x05, 0x36, value));

    // Real hardware returns the compact 11-byte parameter reply without padding.
    const auto shortReply = hex("F0 00 20 6B 05 01 05 01 38 10 F7");
    CHECK(sysex::parseParameterReply(shortReply, 0x05, 0x38, value));
    CHECK_EQ(static_cast<int>(value), 16);
    CHECK(!sysex::parseParameterReply(shortReply, 0x05, 0x36, value));
    CHECK(!sysex::parseParameterReply(shortReply, 0x06, 0x38, value));
    CHECK(!sysex::parseParameterReply(hex("F0 00 20 6B 05 01 05 01 38 F7"), 0x05, 0x38, value));
}

void testLiveMidiOutput() {
    resetMockDevice();
    EngineHarness h;
    CHECK(h.connectDemo().ok);

    CHECK(h.engine.sendMidiMessage({0x90, 60, 100}));
    CHECK(h.engine.sendMidiMessage({0x80, 60, 0}));
    CHECK(h.engine.sendMidiMessage({0xB0, 123, 0}));
    CHECK(!h.engine.sendMidiMessage({0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7}));
    CHECK(!h.engine.sendMidiMessage({0x90}));
    CHECK(!h.engine.sendMidiMessage({0x90, 0x80, 0}));

    std::vector<std::vector<uint8_t>> captured;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (captured.size() < 3 && std::chrono::steady_clock::now() < deadline) {
        auto batch = takeMockMidiMessages();
        for (auto& message : batch) captured.push_back(std::move(message));
        if (captured.size() < 3) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK_EQ(captured.size(), static_cast<size_t>(3));
    if (captured.size() >= 3) {
        CHECK(captured[0] == std::vector<uint8_t>({0x90, 60, 100}));
        CHECK(captured[1] == std::vector<uint8_t>({0x80, 60, 0}));
        CHECK(captured[2] == std::vector<uint8_t>({0xB0, 123, 0}));
    }

    // Incoming MIDI notes (played on the device) are forwarded to the UI queue.
    mockSendMidiInput({0x90, 64, 110});
    mockSendMidiInput({0x80, 64, 0});
    std::vector<std::vector<uint8_t>> inputs;
    const auto inputDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (inputs.size() < 2 && std::chrono::steady_clock::now() < inputDeadline) {
        std::vector<uint8_t> message;
        while (h.engine.pollMidiInput(message)) inputs.push_back(message);
        if (inputs.size() < 2) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK_EQ(inputs.size(), static_cast<size_t>(2));
    if (inputs.size() >= 2) {
        CHECK(inputs[0] == std::vector<uint8_t>({0x90, 64, 110}));
        CHECK(inputs[1] == std::vector<uint8_t>({0x80, 64, 0}));
    }

    auto transport = makeMockTransport();
    std::string err;
    CHECK(transport->open(kDemoPortId, err));
    CHECK(!transport->sendMidi({}));
    CHECK(!transport->sendMidi({0xF0, 0xF7}));
    CHECK(transport->sendMidi({0x90, 64, 127}));
    auto direct = takeMockMidiMessages();
    CHECK_EQ(direct.size(), static_cast<size_t>(1));
    if (!direct.empty()) CHECK(direct[0] == std::vector<uint8_t>({0x90, 64, 127}));
    mockSendMidiInput({0x90, 67, 100});
    std::vector<uint8_t> received;
    CHECK(transport->receiveMidi(received, 200));
    CHECK(received == std::vector<uint8_t>({0x90, 67, 100}));
    transport->close();
    CHECK(!transport->sendMidi({0x80, 64, 0}));
}

void testEngineWithVirtualDevice() {
    resetMockDevice();
    EngineHarness h;

    {
        OpResult r = h.connectDemo("demo:does-not-exist-but-is-accepted");
        CHECK(r.ok);
        CHECK_EQ(r.firmware, std::string("1.0.3.2"));
        CHECK(!r.logs.empty());
    }
    // Disconnect and use the canonical demo port for the rest.
    {
        Command cmd;
        cmd.kind = OpKind::Disconnect;
        CHECK(h.run(cmd).ok);
    }
    {
        OpResult r = h.readAll();
        CHECK(!r.ok);  // not connected yet
    }
    {
        OpResult r = h.connectDemo();
        CHECK(r.ok);
    }

    // Initial demo content.
    OpResult read = h.readAll();
    CHECK(read.ok);
    CHECK(read.message.find("8 sequences") != std::string::npos);
    for (int i = 0; i < kNumSequences; ++i) CHECK(read.slotKnown[static_cast<size_t>(i)]);
    CHECK(read.project == makeDemoProject());
    CHECK(read.settingsKnown);
    CHECK_EQ(static_cast<int>(read.settings.stepLength), 16);
    CHECK_EQ(static_cast<int>(read.settings.gateLength), 2);
    CHECK_EQ(static_cast<int>(read.settings.sync), 0);
    CHECK(!read.logs.empty());

    // Build a project exercising 64 steps, a short sequence and an empty slot.
    Project edited = read.project;
    edited[0].clear();
    for (int i = 0; i < 64; ++i) {
        if (i % 7 == 3) edited[0].setRest(i);
        else edited[0].setNote(i, static_cast<uint8_t>(30 + (i * 5) % 50));
    }
    edited[1].clear();
    edited[1].setNote(0, 60);
    edited[1].setRest(1);
    edited[1].setNote(2, 63);
    edited[2].clear();
    const Sequence untouched = edited[4];
    edited[3].setLength(1);

    OpResult write = h.writeSequences(edited, {0, 1, 2, 3});
    CHECK(write.ok);
    CHECK_EQ(write.writtenSlots.size(), static_cast<size_t>(4));
    CHECK(write.failedSlots.empty());
    CHECK(write.message.find("4 sequences") != std::string::npos);

    OpResult verify = h.readAll();
    CHECK(verify.ok);
    CHECK(verify.project[0] == edited[0]);
    CHECK_EQ(verify.project[0].length, 64);
    CHECK(verify.project[1] == edited[1]);
    CHECK_EQ(verify.project[1].length, 3);
    CHECK(verify.project[2].empty());
    CHECK(verify.project[3] == edited[3]);
    CHECK_EQ(verify.project[3].length, 1);
    CHECK(verify.project[4] == untouched);

    // Exact 32-step sequence must not resurrect the previous second half.
    edited[0].setLength(32);
    CHECK(h.writeSequences(edited, {0}).ok);
    OpResult verify32 = h.readAll();
    CHECK(verify32.ok);
    CHECK_EQ(verify32.project[0].length, 32);
    CHECK(verify32.project[0] == edited[0]);

    // Clock settings round-trip.
    CHECK(h.writeSetting(sysex::kParamStepLength, 32).ok);
    CHECK(h.writeSetting(sysex::kParamGateLength, 3).ok);
    CHECK(h.writeSetting(sysex::kParamSync, 2).ok);
    OpResult settings = h.readSettings();
    CHECK(settings.ok);
    CHECK(settings.settingsKnown);
    CHECK_EQ(static_cast<int>(settings.settings.stepLength), 32);
    CHECK_EQ(static_cast<int>(settings.settings.gateLength), 3);
    CHECK_EQ(static_cast<int>(settings.settings.sync), 2);
    OpResult afterSettings = h.readAll();
    CHECK(afterSettings.ok);
    CHECK_EQ(static_cast<int>(afterSettings.settings.stepLength), 32);
    CHECK_EQ(static_cast<int>(afterSettings.settings.sync), 2);
    CHECK(afterSettings.settings.known);

    // A bad port fails cleanly and does not leave a connection behind.
    {
        Command cmd;
        cmd.kind = OpKind::Disconnect;
        CHECK(h.run(cmd).ok);
    }
    {
        Command cmd;
        cmd.kind = OpKind::Connect;
        cmd.portId = "invalid:port";
        OpResult r = h.run(cmd);
        CHECK(!r.ok);
    }
    CHECK(!h.readAll().ok);
    CHECK(!h.writeSetting(sysex::kParamStepLength, 8).ok);

    // Demo state is persistent across reconnects within one process.
    {
        auto transport = makeMockTransport();
        std::string err;
        CHECK(transport->open(kDemoPortId, err));
        CHECK(transport->isOpen());
        transport->close();
        CHECK(!transport->isOpen());
    }

    // PipeWire port ids are routed to the PipeWire transport and invalid ids
    // fail cleanly whether or not PipeWire support was compiled in.
    {
        auto transport = makeTransport("pipewire:not-a-valid-id");
        CHECK(transport != nullptr);
        std::string err;
        CHECK(!transport->open("pipewire:not-a-valid-id", err));
        CHECK(!err.empty());
        CHECK(!transport->isOpen());
        CHECK(!makeTransport("pipewire:12:client_0")->isOpen());
    }
}

}  // namespace

int main() {
    testNoteNames();
    testSequenceEditing();
    testFileFormat();
    testProtocolMessages();
    testLiveMidiOutput();
    testEngineWithVirtualDevice();

    std::cout << (gFailures == 0 ? "OK" : "FAILED") << ": " << (gChecks - gFailures) << "/" << gChecks
              << " checks passed\n";
    return gFailures == 0 ? 0 : 1;
}
