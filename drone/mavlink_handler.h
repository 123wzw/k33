#pragma once

#include <string>
#include <functional>
#include <cstdint>
#include <vector>

class MAVLinkHandler {
public:
    using CommandCallback = std::function<void(uint16_t command, const std::vector<float>& params)>;

    MAVLinkHandler();
    ~MAVLinkHandler();

    void setCommandCallback(CommandCallback callback);

    void parseMAVLinkMessage(const std::vector<uint8_t>& data);

    static std::vector<uint8_t> createCommandLong(uint16_t command, float param1 = 0,
        float param2 = 0, float param3 = 0, float param4 = 0,
        float param5 = 0, float param6 = 0, float param7 = 0);

    static std::vector<uint8_t> createTakeoffCommand(float altitude);
    static std::vector<uint8_t> createLandCommand();
    static std::vector<uint8_t> createArmCommand(bool arm);
    static std::vector<uint8_t> createModeCommand(uint8_t baseMode, uint32_t customMode);

private:
    CommandCallback commandCallback_;

    static uint16_t crc16(const uint8_t* data, size_t length);
};
