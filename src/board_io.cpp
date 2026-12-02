#include "board_io.h"
#include "pins.h"
#include <Arduino.h>

namespace
{
uint8_t currentRelayMask = 0;
}

void boardWriteRelayMask(uint8_t activeMask)
{
    currentRelayMask = activeMask;
    const uint8_t outputBits = static_cast<uint8_t>(~activeMask);

    digitalWrite(SHIFT_REGISTER_LATCH_PIN, LOW);
    shiftOut(RELAY_SHIFT_DATA_PIN, SHIFT_REGISTER_CLOCK_PIN, MSBFIRST, outputBits);
    digitalWrite(SHIFT_REGISTER_LATCH_PIN, HIGH);
}

void boardIOBegin()
{
    digitalWrite(SHIFT_REGISTER_OE_PIN, HIGH);
    pinMode(SHIFT_REGISTER_OE_PIN, OUTPUT);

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

    uint8_t inputBits = 0;
    for (uint8_t i = 0; i < NUM_INPUTS; ++i)
    {
        inputBits = static_cast<uint8_t>((inputBits << 1) |
                                         (digitalRead(INPUT_SHIFT_DATA_PIN) == HIGH ? 1U : 0U));
        digitalWrite(SHIFT_REGISTER_CLOCK_PIN, HIGH);
        delayMicroseconds(2);
        digitalWrite(SHIFT_REGISTER_CLOCK_PIN, LOW);
        delayMicroseconds(2);
    }

    // Input clocks also shift the relay register; restore it before the next latch.
    boardWriteRelayMask(currentRelayMask);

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
