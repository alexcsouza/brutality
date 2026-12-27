// Brutality — Arturia MicroBrute SysEx protocol helpers.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "sequence.h"

namespace mb::sysex {

// Arturia manufacturer ID (00 20 6B) and MicroBrute family/model bytes.
constexpr uint8_t kManufacturer[3] = {0x00, 0x20, 0x6B};
constexpr uint8_t kFamily[2] = {0x04, 0x00};
constexpr uint8_t kModel[2] = {0x02, 0x01};

constexpr uint8_t kTypeParameter = 0x01;
constexpr uint8_t kTypeGetSequence = 0x03;
constexpr uint8_t kSubtypeGetSequence = 0x3B;
constexpr uint8_t kTypeSetSequence = 0x23;
constexpr uint8_t kSubtypeSequence = 0x3A;

// Parameter codes used by the sequence editor's clock strip.
constexpr uint8_t kParamGateLength = 0x36;
constexpr uint8_t kParamStepLength = 0x38;
constexpr uint8_t kParamSync = 0x3C;

constexpr size_t kSequenceMessageSize = 45;

// Universal Non-Real-Time Identity Request: F0 7E 7F 06 01 F7
std::vector<uint8_t> identityRequest();

// Identity Reply -> firmware version string (e.g. "1.0.3.2").
bool parseIdentityReply(const std::vector<uint8_t>& wire, std::string& version);

// Get 32 sequence steps: F0 00 20 6B 05 01 SN 03 3B slot offset 20 F7
std::vector<uint8_t> getSequenceRequest(uint8_t slot, uint8_t offset, uint8_t counter);

// Set up to 32 sequence steps. count <= 32; the wire message always carries 32 data bytes.
std::vector<uint8_t> setSequenceMessage(uint8_t slot, uint8_t offset, const uint8_t* steps, int count,
                                        uint8_t counter);

// Returns true when wire is the matching sequence reply/echo for the expected request.
bool parseSequenceMessage(const std::vector<uint8_t>& wire, uint8_t expectedCounter, uint8_t expectedSlot,
                          uint8_t expectedOffset, std::array<uint8_t, 32>& data, uint8_t& reportedCount);

// Parameter get/set, used for the MicroBrute's global clock settings.
std::vector<uint8_t> getParameterRequest(uint8_t param, uint8_t counter);
std::vector<uint8_t> setParameterMessage(uint8_t param, uint8_t value, uint8_t counter);
bool parseParameterReply(const std::vector<uint8_t>& wire, uint8_t expectedCounter, uint8_t expectedParam,
                         uint8_t& value);

// Debug helper: "F0 00 20 ...".
std::string hexString(const std::vector<uint8_t>& data);

}  // namespace mb::sysex
