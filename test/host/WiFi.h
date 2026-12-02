#ifndef TEST_WIFI_H
#define TEST_WIFI_H
class WiFiClient {};
struct FakeWiFi
{
    void mode(int) {}
    void begin(const char *, const char *) {}
    int status() { return 3; }
    bool reconnect() { return true; }
    int32_t RSSI() { return -65; }
};
extern FakeWiFi WiFi;
#define WIFI_STA 1
#define WL_CONNECTED 3
#endif
