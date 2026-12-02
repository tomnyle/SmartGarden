#ifndef TEST_HARDWARE_SERIAL_H
#define TEST_HARDWARE_SERIAL_H

#include <stdint.h>
#include <stddef.h>
#include <deque>
#include <vector>

class HardwareSerial
{
public:
    explicit HardwareSerial(int) {}
    void begin(unsigned long, int, int, int) {}
    size_t write(const uint8_t *data, size_t length)
    {
        request.assign(data, data + length);
        return length;
    }
    void flush() {}
    int available() { return static_cast<int>(incoming.size()); }
    int read()
    {
        if (incoming.empty()) return -1;
        const uint8_t value = incoming.front();
        incoming.pop_front();
        return value;
    }
    std::deque<uint8_t> incoming;
    std::vector<uint8_t> request;
};

#endif
