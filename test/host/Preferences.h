#ifndef TEST_PREFERENCES_H
#define TEST_PREFERENCES_H

#include <stdint.h>
#include <stddef.h>

class Preferences
{
public:
    bool begin(const char *, bool) { return available; }
    uint8_t getUChar(const char *, uint8_t fallback) { return saved ? value : fallback; }
    size_t putUChar(const char *, uint8_t next)
    {
        if (!available || failWrite) return 0;
        saved = true;
        value = next;
        return 1;
    }

    bool available = true;
    bool failWrite = false;
    bool saved = false;
    uint8_t value = 0;
};
#endif
