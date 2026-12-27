// Brutality — sequence model and .mbseq file helpers.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace mb {

constexpr int kNumSequences = 8;
constexpr int kMaxSteps = 64;
constexpr int kChunkSize = 32;
constexpr uint8_t kRest = 0x7F;   // "x" in .mbseq files / on the wire
constexpr uint8_t kEmpty = 0x00;  // sequence terminator / padding
constexpr uint8_t kMinNote = 1;
constexpr uint8_t kMaxNote = 126;

// Pitch class names, using the C4 = MIDI 60 convention.
const char* pitchClassName(int midi);
std::string noteName(int midi);  // e.g. 60 -> "C4"

// One MicroBrute sequence: up to 64 steps, each a note (1..126) or a rest (127).
// The optional name is a Brutality editor label (the device itself has no names).
struct Sequence {
    std::array<uint8_t, kMaxSteps> steps{};
    int length = 0;
    std::string name;

    Sequence();

    bool empty() const { return length == 0; }
    uint8_t at(int step) const;
    bool isRestAt(int step) const;
    bool isNoteAt(int step) const;

    // Editing helpers. Editing at or beyond the current length extends the sequence;
    // skipped positions become rests.
    void setNote(int step, uint8_t note);
    void setRest(int step);
    void setLength(int newLength);
    void clear();

    int noteCount() const;
    int restCount() const;
    std::optional<uint8_t> lowestNote() const;
    std::optional<uint8_t> highestNote() const;

    // Shifts every sounding note by delta semitones. Returns false (and leaves the
    // sequence untouched) when any note would leave the legal 1..126 range.
    bool transpose(int delta);
    void reverse();
    // Rotates the pattern one step to the left (first step moves to the end).
    void rotateLeft();

    bool operator==(const Sequence& other) const;
    bool operator!=(const Sequence& other) const { return !(*this == other); }
};

using Project = std::array<Sequence, kNumSequences>;

// Human-readable sequence labels: "Sequence 01".."Sequence 08" unless renamed.
std::string defaultSequenceName(int slot);
std::string sequenceDisplayName(const Sequence& seq, int slot);

// Global clock settings stored on the MicroBrute (read/written with SysEx too).
struct DeviceSettings {
    uint8_t stepLength = 16;  // 4 = 1/4, 8 = 1/8, 16 = 1/16, 32 = 1/32
    uint8_t gateLength = 2;   // 1 = short, 2 = medium, 3 = long
    uint8_t sync = 0;         // 0 = auto, 1 = internal, 2 = external
    bool known = false;

    bool operator==(const DeviceSettings& other) const;
    bool operator!=(const DeviceSettings& other) const { return !(*this == other); }
};

std::string serializeProject(const Project& project);

struct ParseResult {
    bool ok = false;
    Project project{};
    std::string error;
    int line = 0;
};

// Parses the Arturia .mbseq text format. Accepts CRLF or LF line endings,
// arbitrary sequence order, missing sequences and wrapped continuation lines.
ParseResult parseProject(const std::string& text);
ParseResult loadProjectFile(const std::string& path);
bool saveProjectFile(const std::string& path, const Project& project, std::string& error);

// The eight patterns loaded in demo mode (and when no MicroBrute is attached).
Project makeDemoProject();

}  // namespace mb
