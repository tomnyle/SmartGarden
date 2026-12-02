#ifndef TEST_PUBSUBCLIENT_H
#define TEST_PUBSUBCLIENT_H
#include "WiFi.h"
#include "Arduino.h"
#include <map>
#include <string>

class PubSubClient
{
public:
    explicit PubSubClient(WiFiClient &) {}
    void setServer(const char *, uint16_t) {}
    void setCallback(void (*)(char *, byte *, unsigned int)) {}
    void setKeepAlive(uint16_t) {}
    void setSocketTimeout(uint16_t) {}
    bool setBufferSize(uint16_t size) { bufferSize = size; return true; }
    bool connected() { return isConnected; }
    bool publish(const char *topic, const char *payload, bool)
    {
        if (5 + 2 + strlen(topic) + strlen(payload) > bufferSize)
        {
            ++failedPublishes;
            return false;
        }
        messages[topic] = payload;
        return true;
    }
    bool subscribe(const char *) { return true; }
    bool connect(const char *, const char *, const char *, const char *,
                 uint8_t, bool, const char *) { isConnected = true; return true; }
    bool connect(const char *, const char *, uint8_t, bool, const char *)
    { isConnected = true; return true; }
    int state() { return 0; }
    bool loop() { return true; }

    bool isConnected = true;
    uint16_t bufferSize = 256;
    unsigned failedPublishes = 0;
    std::map<std::string, std::string> messages;
};
#endif
