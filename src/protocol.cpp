#include "protocol.h"

#include <cstdio>

namespace mb::sysex {

namespace {

void appendArturiaHeader(std::vector<uint8_t>& msg, uint8_t counter) {
    msg.push_back(0xF0);
    msg.push_back(kManufacturer[0]);
    msg.push_back(kManufacturer[1]);
    msg.push_back(kManufacturer[2]);
    msg.push_back(0x05);
    msg.push_back(0x01);
    msg.push_back(counter & 0x7F);
}

bool hasArturiaHeader(const std::vector<uint8_t>& wire, uint8_t counter) {
    // Parameter replies are only 11 bytes including F0/F7, so this helper must
    // not require the full 45-byte sequence-message length.
    return wire.size() >= 11 && wire.front() == 0xF0 && wire.back() == 0xF7 && wire[1] == kManufacturer[0] &&
           wire[2] == kManufacturer[1] && wire[3] == kManufacturer[2] && wire[4] == 0x05 && wire[5] == 0x01 &&
           wire[6] == (counter & 0x7F);
}

}  // namespace

std::vector<uint8_t> identityRequest() {
    return {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
}

bool parseIdentityReply(const std::vector<uint8_t>& wire, std::string& version) {
    // F0 7E dev 06 02 00 20 6B 04 00 02 01 V0 V1 V2 V3 F7
    if (wire.size() < 17 || wire.front() != 0xF0 || wire.back() != 0xF7) return false;
    if (wire[1] != 0x7E || wire[3] != 0x06 || wire[4] != 0x02) return false;
    if (wire[5] != kManufacturer[0] || wire[6] != kManufacturer[1] || wire[7] != kManufacturer[2]) return false;
    if (wire[8] != kFamily[0] || wire[9] != kFamily[1] || wire[10] != kModel[0] || wire[11] != kModel[1]) return false;
    for (size_t i = 12; i < 16; ++i) {
        if (wire[i] > 0x7F) return false;
    }
    version = std::to_string(wire[12]) + "." + std::to_string(wire[13]) + "." + std::to_string(wire[14]) + "." +
              std::to_string(wire[15]);
    return true;
}

std::vector<uint8_t> getSequenceRequest(uint8_t slot, uint8_t offset, uint8_t counter) {
    std::vector<uint8_t> msg;
    msg.reserve(13);
    appendArturiaHeader(msg, counter);
    msg.push_back(kTypeGetSequence);
    msg.push_back(kSubtypeGetSequence);
    msg.push_back(slot & 0x07);
    msg.push_back(offset);
    msg.push_back(static_cast<uint8_t>(kChunkSize));
    msg.push_back(0xF7);
    return msg;
}

std::vector<uint8_t> setSequenceMessage(uint8_t slot, uint8_t offset, const uint8_t* steps, int count,
                                        uint8_t counter) {
    count = count < 0 ? 0 : (count > kChunkSize ? kChunkSize : count);
    std::vector<uint8_t> msg;
    msg.reserve(kSequenceMessageSize);
    appendArturiaHeader(msg, counter);
    msg.push_back(kTypeSetSequence);
    msg.push_back(kSubtypeSequence);
    msg.push_back(slot & 0x07);
    msg.push_back(offset);
    msg.push_back(static_cast<uint8_t>(count));
    for (int i = 0; i < kChunkSize; ++i) {
        uint8_t value = (i < count && steps != nullptr) ? static_cast<uint8_t>(steps[i] & 0x7F) : kEmpty;
        msg.push_back(value);
    }
    msg.push_back(0xF7);
    return msg;
}

bool parseSequenceMessage(const std::vector<uint8_t>& wire, uint8_t expectedCounter, uint8_t expectedSlot,
                          uint8_t expectedOffset, std::array<uint8_t, 32>& data, uint8_t& reportedCount) {
    if (wire.size() < 13 || !hasArturiaHeader(wire, expectedCounter)) return false;
    if (wire[7] != kTypeSetSequence || wire[8] != kSubtypeSequence) return false;
    if (wire[9] != (expectedSlot & 0x07) || wire[10] != expectedOffset) return false;

    reportedCount = wire[11];
    data.fill(kEmpty);
    const size_t available = wire.size() > 13 ? (wire.size() - 13) : 0;
    const size_t payload = available < 32 ? available : 32;
    for (size_t i = 0; i < payload; ++i) data[i] = wire[12 + i];
    return true;
}

std::vector<uint8_t> getParameterRequest(uint8_t param, uint8_t counter) {
    std::vector<uint8_t> msg;
    msg.reserve(10);
    appendArturiaHeader(msg, counter);
    msg.push_back(0x00);
    msg.push_back(static_cast<uint8_t>((param + 1) & 0x7F));
    msg.push_back(0xF7);
    return msg;
}

std::vector<uint8_t> setParameterMessage(uint8_t param, uint8_t value, uint8_t counter) {
    std::vector<uint8_t> msg;
    msg.reserve(11);
    appendArturiaHeader(msg, counter);
    msg.push_back(kTypeParameter);
    msg.push_back(param);
    msg.push_back(value & 0x7F);
    msg.push_back(0xF7);
    return msg;
}

bool parseParameterReply(const std::vector<uint8_t>& wire, uint8_t expectedCounter, uint8_t expectedParam,
                         uint8_t& value) {
    if (wire.size() < 11 || !hasArturiaHeader(wire, expectedCounter)) return false;
    if (wire[7] != kTypeParameter || wire[8] != expectedParam) return false;
    value = wire[9];
    return true;
}

std::string hexString(const std::vector<uint8_t>& data) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    out.reserve(data.size() * 3);
    for (size_t i = 0; i < data.size(); ++i) {
        if (i) out.push_back(' ');
        out.push_back(digits[(data[i] >> 4) & 0x0F]);
        out.push_back(digits[data[i] & 0x0F]);
    }
    return out;
}

}  // namespace mb::sysex
