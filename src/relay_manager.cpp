#include "relay_manager.h"
#include "board_io.h"
#include <Arduino.h>

RelayManager::RelayManager() : relayMask(0) {}

void RelayManager::begin()
{
    relayMask = 0;
    boardIOBegin();
    Serial.println("[RelayManager] Eight shift-register relays initialized OFF");
}

bool RelayManager::setRelay(uint8_t index, bool state)
{
    if (index >= NUM_RELAYS)
    {
        Serial.printf("[RelayManager] Invalid relay index: %u\n",
                      static_cast<unsigned>(index));
        return false;
    }
    
    const uint8_t bit = static_cast<uint8_t>(1U << index);
    relayMask = state ? static_cast<uint8_t>(relayMask | bit)
                      : static_cast<uint8_t>(relayMask & ~bit);
    boardWriteRelayMask(relayMask);
    
    Serial.printf("[RelayManager] Relay %u -> %s\n",
                  static_cast<unsigned>(index) + 1U, state ? "ON" : "OFF");
    return true;
}

bool RelayManager::getRelayState(uint8_t index) const
{
    return index < NUM_RELAYS && (relayMask & (1U << index)) != 0;
}

void RelayManager::setAllRelays(bool state)
{
    relayMask = state ? 0xFF : 0;
    boardWriteRelayMask(relayMask);
}

bool RelayManager::toggleRelay(uint8_t index)
{
    if (index >= NUM_RELAYS)
    {
        return false;
    }
    return setRelay(index, !getRelayState(index));
}

void RelayManager::printStatus() const
{
    Serial.println("\n========== Relay Status ==========");
    for (uint8_t i = 0; i < NUM_RELAYS; i++)
    {
        Serial.printf("Relay %u: %s\n", static_cast<unsigned>(i) + 1U,
                      getRelayState(i) ? "ON" : "OFF");
    }
    Serial.println("==================================\n");
}
