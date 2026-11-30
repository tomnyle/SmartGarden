#include "board_io.h"
#include "pins.h"
#include <Arduino.h>

void boardWriteRelayMask(uint8_t activeMask)
{
    const uint8_t outputBits = static_cast<uint8_t>(~activeMask);

    digitalWrite(SHIFT_REGISTER_LATCH_PIN, LOW);
    shiftOut(RELAY_SHIFT_DATA_PIN, SHIFT_REGISTER_CLOCK_PIN, MSBFIRST, outputBits);
    digitalWrite(SHIFT_REGISTER_LATCH_PIN, HIGH);
}

void boardIOBegin()
{
    pinMode(SHIFT_REGISTER_OE_PIN, OUTPUT);
    digitalWrite(SHIFT_REGISTER_OE_PIN, HIGH);

    pinMode(SHIFT_REGISTER_LATCH_PIN, OUTPUT);
    pinMode(SHIFT_REGISTER_CLOCK_PIN, OUTPUT);
    pinMode(RELAY_SHIFT_DATA_PIN, OUTPUT);
    pinMode(INPUT_SHIFT_DATA_PIN, INPUT);

    digitalWrite(SHIFT_REGISTER_LATCH_PIN, HIGH);
    digitalWrite(SHIFT_REGISTER_CLOCK_PIN, LOW);
    boardWriteRelayMask(0);

    digitalWrite(SHIFT_REGISTER_OE_PIN, LOW);
}

uint8_t boardReadInputMask()
{
    digitalWrite(SHIFT_REGISTER_LATCH_PIN, LOW);
    delayMicroseconds(2);
    digitalWrite(SHIFT_REGISTER_LATCH_PIN, HIGH);

    const uint8_t inputBits = shiftIn(
        INPUT_SHIFT_DATA_PIN, SHIFT_REGISTER_CLOCK_PIN, MSBFIRST);

    uint8_t activeMask = 0;
    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        const uint8_t bit = static_cast<uint8_t>(1U << INPUT_BIT_MAP[input]);
        if ((inputBits & bit) == 0)
        {
            activeMask |= static_cast<uint8_t>(1U << input);
        }
    }

    return activeMask;
}
