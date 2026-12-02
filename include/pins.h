#ifndef PINS_H
#define PINS_H

#include <stdint.h>

// ESP32_Relay_X8_Modbus uses shared 74HC595/74HC165 shift registers.
constexpr uint8_t NUM_RELAYS = 8;
constexpr uint8_t NUM_INPUTS = 8;

constexpr uint8_t SHIFT_REGISTER_OE_PIN = 13;     // Active low
constexpr uint8_t SHIFT_REGISTER_LATCH_PIN = 25;
constexpr uint8_t SHIFT_REGISTER_CLOCK_PIN = 26;
constexpr uint8_t RELAY_SHIFT_DATA_PIN = 33;
constexpr uint8_t INPUT_SHIFT_DATA_PIN = 27;

// Map logical inputs 1-8 to their bit positions in the 74HC165 byte.
static const uint8_t INPUT_BIT_MAP[NUM_INPUTS] = {4, 3, 5, 2, 6, 1, 7, 0};

#endif // PINS_H
