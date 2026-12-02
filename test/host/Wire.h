#ifndef TEST_WIRE_H
#define TEST_WIRE_H

#include "Arduino.h"

class TwoWire
{
public:
    void begin(int = -1, int = -1) {}
    void beginTransmission(uint8_t) {}
    size_t write(uint8_t) { return 1; }
    uint8_t endTransmission() { return 0; }
    uint8_t requestFrom(uint8_t, uint8_t amount)
    {
        (void)amount;
        index = 0;
        return 2;
    }
    uint8_t read()
    {
        const uint8_t values[] = {0x04, 0xB0};
        return values[index++ % 2];
    }

private:
    unsigned index = 0;
};

extern TwoWire Wire;

#endif
