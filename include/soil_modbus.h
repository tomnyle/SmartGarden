#ifndef SOIL_MODBUS_H
#define SOIL_MODBUS_H

#include <stdint.h>

struct SoilReading
{
    float moisture;
    float temperature;
    float ph;
    uint16_t ec;
    uint16_t nitrogen;
    uint16_t phosphorus;
    uint16_t potassium;
};

uint16_t modbusCrc(const uint8_t *data, unsigned length);
bool decodeSoilResponse(const uint8_t *frame, unsigned length,
                        uint8_t slave, SoilReading &reading);

#endif
