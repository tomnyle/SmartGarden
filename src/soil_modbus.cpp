#include "soil_modbus.h"

uint16_t modbusCrc(const uint8_t *data, unsigned length)
{
    uint16_t crc = 0xFFFF;
    for (unsigned i = 0; i < length; ++i)
    {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
        {
            crc = (crc & 1U) ? (crc >> 1) ^ 0xA001 : crc >> 1;
        }
    }
    return crc;
}

bool decodeSoilResponse(const uint8_t *frame, unsigned length,
                        uint8_t slave, SoilReading &reading)
{
    // The legacy request reads eight registers. Only the first seven
    // have named fields in the old sensor manager.
    if (length != 21 || frame[0] != slave || frame[1] != 3 || frame[2] != 16)
    {
        return false;
    }
    const uint16_t crc = modbusCrc(frame, length - 2);
    if (frame[length - 2] != static_cast<uint8_t>(crc) ||
        frame[length - 1] != static_cast<uint8_t>(crc >> 8))
    {
        return false;
    }

    uint16_t registers[8];
    for (unsigned i = 0; i < 8; ++i)
    {
        registers[i] = static_cast<uint16_t>(frame[3 + i * 2] << 8 |
                                              frame[4 + i * 2]);
    }
    SoilReading candidate = {
        registers[0] / 10.0f,
        static_cast<int16_t>(registers[1]) / 10.0f,
        registers[2] / 10.0f,
        registers[3],
        registers[4],
        registers[5],
        registers[6]
    };
    if (candidate.moisture > 100.0f || candidate.ph > 14.0f)
    {
        return false;
    }
    reading = candidate;
    return true;
}
