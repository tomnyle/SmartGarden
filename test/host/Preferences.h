#ifndef TEST_PREFERENCES_H
#define TEST_PREFERENCES_H

#include <map>
#include <string>

class Preferences
{
public:
    bool begin(const char *, bool) { return true; }
    uint8_t getUChar(const char *key, uint8_t fallback)
    {
        return bytes.count(key) ? bytes[key] : fallback;
    }
    size_t putUChar(const char *key, uint8_t value)
    {
        bytes[key] = value;
        return sizeof(value);
    }
    float getFloat(const char *key, float fallback)
    {
        return floats.count(key) ? floats[key] : fallback;
    }
    size_t putFloat(const char *key, float value)
    {
        floats[key] = value;
        return sizeof(value);
    }

    static std::map<std::string, uint8_t> bytes;
    static std::map<std::string, float> floats;
};

std::map<std::string, uint8_t> Preferences::bytes;
std::map<std::string, float> Preferences::floats;

#endif
