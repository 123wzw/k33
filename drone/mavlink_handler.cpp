#include "mavlink_handler.h"
#include <cstring>
#include <iostream>

MAVLinkHandler::MAVLinkHandler() {
}

MAVLinkHandler::~MAVLinkHandler() {
}

void MAVLinkHandler::setCommandCallback(CommandCallback callback) {
    commandCallback_ = callback;
}

void MAVLinkHandler::parseMAVLinkMessage(const std::vector<uint8_t>& data) {
    if (data.size() < 8) {
        return;
    }

    if (data[0] != 0xFD) {
        return;
    }

    uint8_t payloadLen = data[1];
    uint8_t msgId = data[5];

    if (data.size() < static_cast<size_t>(payloadLen + 12)) {
        return;
    }

    if (msgId == 76) {
        uint16_t command = *reinterpret_cast<const uint16_t*>(&data[12 + 24]);
        std::vector<float> params(7);

        for (int i = 0; i < 7; ++i) {
            params[i] = *reinterpret_cast<const float*>(&data[12 + i * 4]);
        }

        std::cout << "Received MAVLink command: " << command << std::endl;

        if (commandCallback_) {
            commandCallback_(command, params);
        }
    }
}

std::vector<uint8_t> MAVLinkHandler::createCommandLong(uint16_t command, float param1,
    float param2, float param3, float param4,
    float param5, float param6, float param7) {
    std::vector<uint8_t> payload(33, 0);

    *reinterpret_cast<float*>(&payload[0]) = param1;
    *reinterpret_cast<float*>(&payload[4]) = param2;
    *reinterpret_cast<float*>(&payload[8]) = param3;
    *reinterpret_cast<float*>(&payload[12]) = param4;
    *reinterpret_cast<float*>(&payload[16]) = param5;
    *reinterpret_cast<float*>(&payload[20]) = param6;
    *reinterpret_cast<float*>(&payload[24]) = param7;
    *reinterpret_cast<uint16_t*>(&payload[28]) = command;
    payload[30] = 1;
    payload[31] = 0;
    payload[32] = 0;

    std::vector<uint8_t> message(12 + payload.size() + 2, 0);
    message[0] = 0xFD;
    message[1] = static_cast<uint8_t>(payload.size());
    message[2] = 0;
    message[3] = 0;
    message[4] = 0;
    message[5] = 0;
    message[6] = 1;
    message[7] = 0;
    message[8] = 76;

    std::memcpy(&message[12], payload.data(), payload.size());

    uint16_t crc = crc16(message.data() + 1, 10 + payload.size());
    message[12 + payload.size()] = crc & 0xFF;
    message[12 + payload.size() + 1] = (crc >> 8) & 0xFF;

    return message;
}

std::vector<uint8_t> MAVLinkHandler::createTakeoffCommand(float altitude) {
    return createCommandLong(22, 0, 0, 0, 0, 0, 0, altitude);
}

std::vector<uint8_t> MAVLinkHandler::createLandCommand() {
    return createCommandLong(21, 0, 0, 0, 0, 0, 0, 0);
}

std::vector<uint8_t> MAVLinkHandler::createArmCommand(bool arm) {
    return createCommandLong(400, arm ? 1.0f : 0.0f, 0, 0, 0, 0, 0, 0);
}

std::vector<uint8_t> MAVLinkHandler::createModeCommand(uint8_t baseMode, uint32_t customMode) {
    std::vector<uint8_t> payload(6, 0);
    payload[0] = baseMode;
    *reinterpret_cast<uint32_t*>(&payload[1]) = customMode;
    payload[5] = 0;

    std::vector<uint8_t> message(12 + payload.size() + 2, 0);
    message[0] = 0xFD;
    message[1] = static_cast<uint8_t>(payload.size());
    message[2] = 0;
    message[3] = 0;
    message[4] = 0;
    message[5] = 0;
    message[6] = 1;
    message[7] = 0;
    message[8] = 11;

    std::memcpy(&message[12], payload.data(), payload.size());

    uint16_t crc = crc16(message.data() + 1, 10 + payload.size());
    message[12 + payload.size()] = crc & 0xFF;
    message[12 + payload.size() + 1] = (crc >> 8) & 0xFF;

    return message;
}

uint16_t MAVLinkHandler::crc16(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFF;
    static const uint16_t poly = 0x1021;

    for (size_t i = 0; i < length; ++i) {
        for (int bit = 0; bit < 8; ++bit) {
            bool bit1 = (crc >> 15) & 1;
            bool bit2 = (data[i] >> (7 - bit)) & 1;
            crc <<= 1;
            if (bit1 ^ bit2) {
                crc ^= poly;
            }
        }
    }

    return crc & 0xFFFF;
}
