#ifndef TEST_DHT_H
#define TEST_DHT_H

#define DHT22 22
class DHT
{
public:
    DHT(unsigned, unsigned) {}
    void begin() {}
    float readTemperature() { return temperature; }
    float readHumidity() { return humidity; }
    float temperature = 25.5f;
    float humidity = 65.0f;
};

#endif
