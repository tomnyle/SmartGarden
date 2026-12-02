#ifndef RELAY_MANAGER_H
#define RELAY_MANAGER_H

#include <stdint.h>
#include "pins.h"

#define RELAY_ON true
#define RELAY_OFF false

typedef struct {
    uint8_t relayIndex;
    bool state;
} RelayCommand;

class RelayManager {
public:
    RelayManager();
    
    void begin();
    
    // Set relay state
    bool setRelay(uint8_t index, bool state);
    
    // Get relay state
    bool getRelayState(uint8_t index) const;
    
    // Set all relays
    void setAllRelays(bool state);
    
    // Toggle relay
    bool toggleRelay(uint8_t index);
    
    // Print status
    void printStatus() const;
    
private:
    uint8_t relayMask;
};

#endif // RELAY_MANAGER_H
