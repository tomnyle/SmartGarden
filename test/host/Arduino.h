#ifndef TEST_ARDUINO_H
#define TEST_ARDUINO_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include "Wire.h"

using byte = uint8_t;
#define LOW 0
#define HIGH 1
#define INPUT 0
#define OUTPUT 1
#define MSBFIRST 1
#define SERIAL_8N1 0

extern unsigned long fakeMillis;
extern int fakeLocalHour;
extern bool fakeLocalTimeAvailable;
extern uint8_t fakeInputBits;
extern uint8_t fakeRelayBits;
extern unsigned fakeInputBitIndex;
extern uint8_t fakeShiftBits;
extern uint8_t fakeDataLevel;
extern uint8_t fakeLatchLevel;

struct FakeSerial
{
    void begin(unsigned long) {}
    template <typename... Args> void printf(const char *, Args...) {}
    void println(const char * = "") {}
};
extern FakeSerial Serial;
struct FakeESP
{
    uint32_t getFreeHeap() { return 123456; }
};
extern FakeESP ESP;

inline unsigned long millis() { return fakeMillis; }
inline void delay(unsigned long ms) { fakeMillis += ms; }
inline void delayMicroseconds(unsigned int) {}
inline void configTime(long, int, const char *) {}
inline bool getLocalTime(struct tm *timeInfo, uint32_t)
{
    if (!fakeLocalTimeAvailable) return false;
    *timeInfo = {};
    timeInfo->tm_hour = fakeLocalHour;
    return true;
}
inline void pinMode(uint8_t, uint8_t) {}
inline void digitalWrite(uint8_t pin, uint8_t value)
{
    if (pin == 33) fakeDataLevel = value;
    if (pin == 26 && value == HIGH)
        fakeShiftBits = static_cast<uint8_t>((fakeShiftBits << 1) | fakeDataLevel);
    if (pin == 25)
    {
        if (fakeLatchLevel == LOW && value == HIGH) fakeRelayBits = fakeShiftBits;
        fakeLatchLevel = value;
    }
}
inline void shiftOut(uint8_t, uint8_t, uint8_t, uint8_t value)
{
    fakeShiftBits = value;
    fakeDataLevel = value & 1U;
}
inline int digitalRead(uint8_t)
{
    const unsigned shift = 7U - fakeInputBitIndex % 8U;
    ++fakeInputBitIndex;
    return (fakeInputBits >> shift) & 1U;
}

#endif
