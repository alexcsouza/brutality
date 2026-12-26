#include "sequence.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace mb {

namespace {

constexpr const char* kPitchClasses[12] = {"C",  "C#", "D",  "D#", "E",  "F",
                                           "F#", "G",  "G#", "A",  "A#", "B"};

std::string trim(const std::string& s) {
    size_t begin = 0;
    while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
    size_t end = s.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(begin, end - begin);
}

std::vector<std::string> splitWhitespace(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string token;
    while (in >> token) out.push_back(token);
    return out;
}

Sequence makeSequence(std::initializer_list<int> values) {
    Sequence seq;
    int step = 0;
    for (int value : values) {
        if (step >= kMaxSteps) break;
        if (value < 0) {
            seq.setRest(step);
        } else {
            seq.setNote(step, static_cast<uint8_t>(value));
        }
        ++step;
    }
    return seq;
}

}  // namespace

const char* pitchClassName(int midi) {
    if (midi < 0) return "-";
    return kPitchClasses[((midi % 12) + 12) % 12];
}

std::string noteName(int midi) {
    if (midi < 0 || midi > 127) return "--";
    int octave = midi / 12 - 1;
    return std::string(pitchClassName(midi)) + std::to_string(octave);
}

std::string defaultSequenceName(int slot) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "Sequence %02d", slot + 1);
    return buf;
}

std::string sequenceDisplayName(const Sequence& seq, int slot) {
    return seq.name.empty() ? defaultSequenceName(slot) : seq.name;
}

Sequence::Sequence() {
    steps.fill(kRest);
}

uint8_t Sequence::at(int step) const {
    if (step < 0 || step >= kMaxSteps) return kRest;
    return steps[static_cast<size_t>(step)];
}

bool Sequence::isRestAt(int step) const {
    return at(step) == kRest;
}

bool Sequence::isNoteAt(int step) const {
    uint8_t value = at(step);
    return value >= kMinNote && value <= kMaxNote;
}

void Sequence::setNote(int step, uint8_t note) {
    if (step < 0 || step >= kMaxSteps) return;
    if (note == kRest || note == kEmpty) {
        setRest(step);
        return;
    }
    note = std::clamp(note, kMinNote, kMaxNote);
    for (int i = length; i < step; ++i) steps[static_cast<size_t>(i)] = kRest;
    steps[static_cast<size_t>(step)] = note;
    if (step >= length) length = step + 1;
}

void Sequence::setRest(int step) {
    if (step < 0 || step >= kMaxSteps) return;
    for (int i = length; i < step; ++i) steps[static_cast<size_t>(i)] = kRest;
    steps[static_cast<size_t>(step)] = kRest;
    if (step >= length) length = step + 1;
}

void Sequence::setLength(int newLength) {
    newLength = std::clamp(newLength, 0, kMaxSteps);
    if (newLength < length) {
        for (int i = newLength; i < length; ++i) steps[static_cast<size_t>(i)] = kRest;
    } else {
        for (int i = length; i < newLength; ++i) steps[static_cast<size_t>(i)] = kRest;
    }
    length = newLength;
}

void Sequence::clear() {
    steps.fill(kRest);
    length = 0;
}

int Sequence::noteCount() const {
    int count = 0;
    for (int i = 0; i < length; ++i) {
        if (isNoteAt(i)) ++count;
    }
    return count;
}

int Sequence::restCount() const {
    return length - noteCount();
}

std::optional<uint8_t> Sequence::lowestNote() const {
    std::optional<uint8_t> result;
    for (int i = 0; i < length; ++i) {
        uint8_t value = steps[static_cast<size_t>(i)];
        if (value >= kMinNote && value <= kMaxNote) {
            if (!result || value < *result) result = value;
        }
    }
    return result;
}

std::optional<uint8_t> Sequence::highestNote() const {
    std::optional<uint8_t> result;
    for (int i = 0; i < length; ++i) {
        uint8_t value = steps[static_cast<size_t>(i)];
        if (value >= kMinNote && value <= kMaxNote) {
            if (!result || value > *result) result = value;
        }
    }
    return result;
}

bool Sequence::transpose(int delta) {
    for (int i = 0; i < length; ++i) {
        uint8_t value = steps[static_cast<size_t>(i)];
        if (value < kMinNote || value > kMaxNote) continue;
        int moved = static_cast<int>(value) + delta;
        if (moved < kMinNote || moved > kMaxNote) return false;
    }
    for (int i = 0; i < length; ++i) {
        uint8_t& value = steps[static_cast<size_t>(i)];
        if (value >= kMinNote && value <= kMaxNote) {
            value = static_cast<uint8_t>(static_cast<int>(value) + delta);
        }
    }
    return true;
}

void Sequence::reverse() {
    std::reverse(steps.begin(), steps.begin() + length);
}

void Sequence::rotateLeft() {
    if (length <= 1) return;
    uint8_t first = steps[0];
    for (int i = 0; i + 1 < length; ++i) steps[static_cast<size_t>(i)] = steps[static_cast<size_t>(i + 1)];
    steps[static_cast<size_t>(length - 1)] = first;
}

bool Sequence::operator==(const Sequence& other) const {
    if (length != other.length) return false;
    for (int i = 0; i < length; ++i) {
        if (steps[static_cast<size_t>(i)] != other.steps[static_cast<size_t>(i)]) return false;
    }
    return true;
}

bool DeviceSettings::operator==(const DeviceSettings& other) const {
    return stepLength == other.stepLength && gateLength == other.gateLength && sync == other.sync;
}

std::string serializeProject(const Project& project) {
    std::string out;
    out.reserve(4096);
    for (int slot = 0; slot < kNumSequences; ++slot) {
        const Sequence& seq = project[static_cast<size_t>(slot)];
        if (!seq.name.empty()) {
            std::string clean = seq.name;
            clean.erase(std::remove_if(clean.begin(), clean.end(),
                                       [](unsigned char c) { return c == '\r' || c == '\n'; }),
                        clean.end());
            if (!clean.empty()) {
                out += "# name ";
                out += std::to_string(slot + 1);
                out += ": ";
                out += clean;
                out += "\r\n";
            }
        }
        out += std::to_string(slot + 1);
        out += ':';
        for (int step = 0; step < seq.length; ++step) {
            uint8_t value = seq.steps[static_cast<size_t>(step)];
            out += ' ';
            if (value == kRest) {
                out += 'x';
            } else {
                out += std::to_string(static_cast<unsigned>(value));
            }
        }
        out += "\r\n";
    }
    return out;
}

ParseResult parseProject(const std::string& text) {
    ParseResult result;
    result.project = Project{};
    std::array<bool, kNumSequences> seen{};

    std::string input = text;
    // Strip a UTF-8 BOM if present.
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
        static_cast<unsigned char>(input[1]) == 0xBB && static_cast<unsigned char>(input[2]) == 0xBF) {
        input.erase(0, 3);
    }

    auto fail = [&](int line, const std::string& message) {
        result.ok = false;
        result.line = line;
        result.error = "Line " + std::to_string(line) + ": " + message;
        return result;
    };

    int current = -1;
    bool endedByZero = false;
    bool foundHeader = false;
    int lineNumber = 0;

    size_t pos = 0;
    while (pos <= input.size()) {
        size_t newline = input.find('\n', pos);
        std::string rawLine = input.substr(pos, newline == std::string::npos ? std::string::npos : newline - pos);
        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();
        ++lineNumber;
        if (newline == std::string::npos) {
            if (rawLine.empty() && pos == input.size()) break;
        }
        std::string line = trim(rawLine);

        // Optional metadata comments: "# name 1: Bassline". Other comment lines
        // are ignored so projects stay forward-compatible.
        if (!line.empty() && line[0] == '#') {
            const size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::istringstream header(line.substr(1, colon - 1));
                std::string keyword;
                std::string number;
                if (header >> keyword >> number) {
                    std::string lower = keyword;
                    std::transform(lower.begin(), lower.end(), lower.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    bool digits = !number.empty();
                    for (char c : number) {
                        if (!std::isdigit(static_cast<unsigned char>(c))) digits = false;
                    }
                    if (lower == "name" && digits) {
                        int index = 0;
                        try {
                            index = std::stoi(number);
                        } catch (...) {
                            index = 0;
                        }
                        if (index >= 1 && index <= kNumSequences) {
                            std::string name = trim(line.substr(colon + 1));
                            if (!name.empty()) result.project[static_cast<size_t>(index - 1)].name = name;
                        }
                    }
                }
            }
            if (newline == std::string::npos) break;
            pos = newline + 1;
            continue;
        }

        if (!line.empty()) {
            size_t colon = line.find(':');
            std::string stepText = line;
            if (colon != std::string::npos) {
                std::string prefix = trim(line.substr(0, colon));
                bool numeric = !prefix.empty();
                for (char c : prefix) {
                    if (!std::isdigit(static_cast<unsigned char>(c))) numeric = false;
                }
                if (numeric) {
                    int index = 0;
                    try {
                        index = std::stoi(prefix);
                    } catch (...) {
                        index = 0;
                    }
                    if (index < 1 || index > kNumSequences) {
                        return fail(lineNumber, "sequence number must be between 1 and 8");
                    }
                    int slot = index - 1;
                    if (seen[static_cast<size_t>(slot)]) {
                        return fail(lineNumber, "sequence " + std::to_string(index) + " is defined more than once");
                    }
                    seen[static_cast<size_t>(slot)] = true;
                    current = slot;
                    foundHeader = true;
                    endedByZero = false;
                    stepText = line.substr(colon + 1);
                } else if (current < 0) {
                    return fail(lineNumber, "expected a sequence header such as \"1:\"");
                }
            } else if (current < 0) {
                return fail(lineNumber, "expected a sequence header such as \"1:\"");
            }

            if (current >= 0 && !endedByZero) {
                Sequence& seq = result.project[static_cast<size_t>(current)];
                for (const std::string& token : splitWhitespace(stepText)) {
                    if (seq.length >= kMaxSteps) {
                        return fail(lineNumber, "sequence " + std::to_string(current + 1) + " has more than 64 steps");
                    }
                    if (token == "x" || token == "X" || token == "-") {
                        seq.setRest(seq.length);
                        continue;
                    }
                    bool validNumber = true;
                    for (char c : token) {
                        if (!std::isdigit(static_cast<unsigned char>(c))) validNumber = false;
                    }
                    if (!validNumber) {
                        return fail(lineNumber, "invalid step \"" + token + "\" (use 1..126 or x for a rest)");
                    }
                    long value = 0;
                    try {
                        size_t used = 0;
                        value = std::stol(token, &used, 10);
                        if (used != token.size()) validNumber = false;
                    } catch (...) {
                        validNumber = false;
                    }
                    if (!validNumber) {
                        return fail(lineNumber, "invalid step \"" + token + "\"");
                    }
                    if (value == kEmpty) {
                        // Zero is the end-of-sequence marker in raw dumps. Treat it as
                        // "no more steps" so padded files still load cleanly.
                        endedByZero = true;
                        break;
                    }
                    if (value < 0 || value > 127) {
                        return fail(lineNumber, "note " + token + " is outside 1..126");
                    }
                    if (value == kRest) {
                        seq.setRest(seq.length);
                    } else {
                        seq.setNote(seq.length, static_cast<uint8_t>(value));
                    }
                }
            }
        }

        if (newline == std::string::npos) break;
        pos = newline + 1;
    }

    if (!foundHeader) {
        result.line = 0;
        result.error = "No sequence lines found. Expected lines such as \"1: 36 x 48 ...\".";
        result.ok = false;
        return result;
    }

    result.ok = true;
    return result;
}

ParseResult loadProjectFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        ParseResult result;
        result.error = "Could not open " + path;
        return result;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        ParseResult result;
        result.error = "Could not read " + path;
        return result;
    }
    return parseProject(buffer.str());
}

bool saveProjectFile(const std::string& path, const Project& project, std::string& error) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "Could not open " + path + " for writing";
        return false;
    }
    out << serializeProject(project);
    out.flush();
    if (!out) {
        error = "Could not write " + path;
        return false;
    }
    return true;
}

Project makeDemoProject() {
    Project project{};
    project[0] = makeSequence({36, -1, 48, 36, 39, -1, 46, 36, 43, 36, -1, 41, 39, 48, -1, 43});
    project[1] = makeSequence({60, 63, 67, 72, 75, 72, 67, 63, 60, 63, 67, 72, 75, 72, 67, -1,
                               55, 60, 63, 67, 72, 67, 63, 60, 55, 60, 63, 67, 72, 75, 72, -1});
    project[2] = makeSequence({72, -1, -1, 70, 67, -1, 63, 62, 60, -1, -1, 58, 55, 58, 60, 63});
    project[3] = makeSequence({36, 48, 36, 48, 39, 51, 39, 51, 41, 53, 41, 53, 43, 55, 43, -1});
    project[4] = makeSequence({48, -1, -1, 48, 51, -1, 55, -1});
    project[5] = makeSequence({36, 39, 41, 43, 46, 48, 50, 51, 53, 55, 58, 60, 62, 63, 65, 67,
                               67, 65, 63, 62, 60, 58, 55, 53, 51, 50, 48, 46, 43, 41, 39, 36});
    project[6] = makeSequence({67, -1, 70, 72, -1, 75, 72, 70, 67, -1, 65, 67, -1, 63, 62, 60});
    project[7] = makeSequence({60, 60, -1, 60, 63, 63, -1, 63, 67, 67, -1, 67, 65, 65, 63, 62});
    return project;
}

}  // namespace mb
