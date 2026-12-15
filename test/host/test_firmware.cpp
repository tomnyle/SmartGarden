#include "Arduino.h"
#include "WiFi.h"
#include <assert.h>
#include <cstring>

unsigned long fakeMillis = 0;
int fakeLocalHour = 12;
bool fakeLocalTimeAvailable = true;
uint8_t fakeInputBits = 0xFF;
uint8_t fakeRelayBits = 0;
unsigned fakeInputBitIndex = 0;
uint8_t fakeShiftBits = 0;
uint8_t fakeDataLevel = 0;
uint8_t fakeLatchLevel = 0;
FakeSerial Serial;
FakeWiFi WiFi;
FakeESP ESP;
TwoWire Wire;

#include "../../src/smartgarden.cpp"

static void command(const char *topic, const char *payload)
{
    mqttCallback(const_cast<char *>(topic),
                 reinterpret_cast<byte *>(const_cast<char *>(payload)),
                 static_cast<unsigned>(strlen(payload)));
}

static void respond(uint16_t moisture)
{
    uint8_t frame[19] = {1, 3, 14};
    const uint16_t data[7] = {moisture, 200, 1200, 68, 45, 35, 50};
    for (unsigned i = 0; i < 7; ++i)
    {
        frame[3 + i * 2] = static_cast<uint8_t>(data[i] >> 8);
        frame[4 + i * 2] = static_cast<uint8_t>(data[i]);
    }
    const uint16_t crc = modbusCrc(frame, 17);
    frame[17] = static_cast<uint8_t>(crc);
    frame[18] = static_cast<uint8_t>(crc >> 8);
    for (uint8_t value : frame) soilSerial.incoming.push_back(value);
}

int main()
{
    setup();
    publishDiscovery();
    assert(mqttClient.failedPublishes == 0);
    const char *sensorIds[] = {
        "soil_moisture", "soil_temp", "ph", "ec", "nitrogen", "phosphorus", "potassium",
        "wifi_rssi", "uptime", "free_heap", "air_temp", "air_humidity", "light_lux"
    };
    for (const char *id : sensorIds)
    {
        const std::string topic = std::string("homeassistant/sensor/smartgarden_") + id + "/config";
        assert(mqttClient.messages.count(topic) == 1);
    }
    publishAllStates();
    assert(mqttClient.messages["smartgarden/diagnostics/wifi_rssi/state"] == "-65");
    assert(mqttClient.messages["smartgarden/diagnostics/free_heap/state"] == "123456");
    assert(mqttClient.messages.count("smartgarden/sensors/soil_moisture/state") == 0);
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    command(MODE_COMMAND_TOPIC, "AUTO");
    assert(controlMode == ControlMode::Manual);

    fakeMillis += SENSOR_READ_INTERVAL;
    scanSoilSensor();
    assert(soilSerial.request.size() == 8);
    assert(soilSerial.request[4] == 0 && soilSerial.request[5] == 7);
    assert(modbusCrc(soilSerial.request.data(), 6) ==
           (soilSerial.request[6] | soilSerial.request[7] << 8));
    respond(490);
    scanSoilSensor();
    assert(soilValid && soil.moisture == 49.0f);
    assert(mqttClient.messages["smartgarden/sensors/soil_moisture/state"] == "49.0");
    assert(mqttClient.messages["smartgarden/sensors/soil_temp/state"] == "20.0");
    assert(mqttClient.messages["smartgarden/sensors/ph/state"] == "6.8");
    assert(mqttClient.messages["smartgarden/sensors/ec/state"] == "1200");
    assert(mqttClient.messages["smartgarden/sensors/nitrogen/state"] == "45");
    assert(mqttClient.messages["smartgarden/sensors/phosphorus/state"] == "35");
    assert(mqttClient.messages["smartgarden/sensors/potassium/state"] == "50");
    command(MODE_COMMAND_TOPIC, "AUTO");
    updateAutoControl();
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    const unsigned long firstStart = pumpStartedAt;
    command(MODE_COMMAND_TOPIC, "AUTO");
    updateAutoControl();
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    assert(pumpStartedAt == firstStart);

    fakeMillis += SENSOR_READ_INTERVAL;
    scanSoilSensor();
    respond(700);
    scanSoilSensor();
    updateAutoControl();
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX));

    fakeMillis += SENSOR_READ_INTERVAL;
    scanSoilSensor();
    respond(490);
    scanSoilSensor();
    updateAutoControl();
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    fakeMillis += SENSOR_READ_INTERVAL;
    scanSoilSensor();
    fakeMillis += RS485_READ_TIMEOUT;
    scanSoilSensor();
    assert(!soilValid && controlMode == ControlMode::Manual);
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    assert(mqttClient.messages[SOIL_STATUS_TOPIC] == "offline");
    publishDiagnostics();
    assert(mqttClient.messages["smartgarden/diagnostics/wifi_rssi/state"] == "-65");

    command("smartgarden/relay/6/set", "ON");
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    fakeMillis += SOIL_PUMP_MAX_ON_MS / 2;
    command("smartgarden/relay/6/set", "ON");
    fakeMillis += SOIL_PUMP_MAX_ON_MS / 2;
    checkPumpTimeout();
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX) && pumpTimeout);
    command("smartgarden/relay/6/set", "ON");
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    command("smartgarden/relay/6/set", "OFF");
    assert(!pumpTimeout);
    command("smartgarden/relay/6/set", "ON");
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    soilFailure("test");
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    const uint8_t relayBeforeScan = fakeRelayBits;
    fakeInputBits = 0xEF;
    assert(boardReadInputMask() == 1);
    assert(fakeRelayBits == relayBeforeScan);
    assert(boardReadInputMask() == 1);
    assert(fakeRelayBits == relayBeforeScan);
    for (unsigned i = 0; i < NUM_INPUTS; ++i)
    {
        fakeInputBits = static_cast<uint8_t>(0xFFU ^ (1U << INPUT_BIT_MAP[i]));
        assert(boardReadInputMask() == (1U << i));
        assert(fakeRelayBits == relayBeforeScan);
    }

    SoilReading reading = {};
    uint8_t invalid[19] = {1, 3, 14};
    assert(!decodeSoilResponse(invalid, sizeof(invalid), 1, reading));
    scanAirSensor();
    assert(airValid);
    assert(mqttClient.messages["smartgarden/sensors/air_temp/state"] == "25.5");
    assert(mqttClient.messages["smartgarden/sensors/air_humidity/state"] == "65.0");
    assert(mqttClient.messages[AIR_STATUS_TOPIC] == "online");
    const std::string lastAirTemperature = mqttClient.messages["smartgarden/sensors/air_temp/state"];
    airDht.temperature = NAN;
    fakeMillis += SENSOR_READ_INTERVAL;
    scanAirSensor();
    assert(!airValid);
    assert(mqttClient.messages[AIR_STATUS_TOPIC] == "offline");
    assert(mqttClient.messages["smartgarden/sensors/air_temp/state"] == lastAirTemperature);
    airDht.temperature = 26.0f;
    fakeMillis += SENSOR_READ_INTERVAL;
    scanAirSensor();
    assert(airValid && mqttClient.messages[AIR_STATUS_TOPIC] == "online");
    fakeMillis += SENSOR_READ_INTERVAL;
    scanLightSensor();
    assert(lightRequestPending);
    fakeMillis += 180;
    scanLightSensor();
    assert(lightValid);
    assert(fabs(lightLux - 1000.0f) < 0.01f);
    assert(mqttClient.messages["smartgarden/sensors/light_lux/state"] == "1000.0");
    assert(mqttClient.messages[LIGHT_STATUS_TOPIC] == "online");
    assert(!decodeSoilResponse(invalid, 18, 1, reading));
    const uint16_t crc = modbusCrc(invalid, 17);
    invalid[17] = static_cast<uint8_t>(crc);
    invalid[18] = static_cast<uint8_t>(crc >> 8);
    assert(decodeSoilResponse(invalid, sizeof(invalid), 1, reading));
    assert(!decodeSoilResponse(invalid, sizeof(invalid), 2, reading));
    invalid[4] = 1;
    assert(!decodeSoilResponse(invalid, sizeof(invalid), 1, reading));
    invalid[3] = 4;
    invalid[4] = 0;
    const uint16_t outOfRangeCrc = modbusCrc(invalid, 17);
    invalid[17] = static_cast<uint8_t>(outOfRangeCrc);
    invalid[18] = static_cast<uint8_t>(outOfRangeCrc >> 8);
    assert(!decodeSoilResponse(invalid, sizeof(invalid), 1, reading));
    invalid[3] = 0;
    invalid[4] = 0;
    invalid[10] = 141;
    const uint16_t phCrc = modbusCrc(invalid, 17);
    invalid[17] = static_cast<uint8_t>(phCrc);
    invalid[18] = static_cast<uint8_t>(phCrc >> 8);
    assert(!decodeSoilResponse(invalid, sizeof(invalid), 1, reading));
    fakeMillis += DIAGNOSTIC_INTERVAL_MS;
    loop();
    assert(mqttClient.messages["smartgarden/diagnostics/uptime/state"] ==
           std::to_string(fakeMillis / 1000UL));
    assert(mqttClient.failedPublishes == 0);

    assert(mqttClient.messages.count("homeassistant/select/smartgarden_crop/config") == 1);
    assert(mqttClient.messages.count("homeassistant/number/smartgarden_light_target/config") == 1);
    uint8_t cropCount = 0;
    const CropProfile *crops = CropProfileStore::getAllCrops(cropCount);
    assert(cropCount == 13);
    for (uint8_t i = 0; i < cropCount; ++i)
        assert(mqttClient.messages["homeassistant/select/smartgarden_crop/config"].find(crops[i].name) != std::string::npos);
    command(MQTT_TOPIC_CROP_SELECT, "Cúc hoa mi");
    assert(selectedCropId == CROP_CHAMOMILE);
    command(LIGHT_TARGET_COMMAND_TOPIC, "7000");
    command(MQTT_TOPIC_CROP_SELECT, "Cà chua");
    assert(selectedCropId == CROP_TOMATO);
    assert(mqttClient.messages[MQTT_TOPIC_CROP_STATE] == "Cà chua");
    command(MQTT_TOPIC_CROP_SELECT, "unknown");
    assert(selectedCropId == CROP_TOMATO);
    command(LIGHT_TARGET_COMMAND_TOPIC, "6000");
    assert(cropLightTargets[CROP_TOMATO - 1] == 6000);
    command(LIGHT_TARGET_COMMAND_TOPIC, "nan");
    assert(cropLightTargets[CROP_TOMATO - 1] == 6000);
    command(LIGHT_TARGET_COMMAND_TOPIC, "100000");
    assert(cropLightTargets[CROP_TOMATO - 1] == 6000);
    soilValid = true;
    pumpTimeout = false;
    soil.moisture = 55;
    command(MODE_COMMAND_TOPIC, "AUTO");
    updateAutoControl();
    assert(relayManager.getRelayState(IRRIGATION_RELAY_INDEX));
    soil.moisture = 80;
    updateAutoControl();
    assert(!relayManager.getRelayState(IRRIGATION_RELAY_INDEX));

    lightValid = true;
    lightLux = 5000;
    lastLightSuccess = fakeMillis;
    fakeLocalTimeAvailable = false;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeLocalTimeAvailable = true;
    fakeLocalHour = 5;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeLocalHour = 6;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    lightLux = 7000;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    lightLux = 5000;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeLocalHour = 20;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    fakeLocalHour = 12;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    lightValid = false;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    lightValid = true;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += SENSOR_READ_INTERVAL + 2001;
    updateGrowLightControl();
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    command("smartgarden/relay/8/set", "ON");
    assert(controlMode == ControlMode::Auto);
    command("smartgarden/relay/8/set", "OFF");
    assert(controlMode == ControlMode::Manual);
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    command(MODE_COMMAND_TOPIC, "AUTO");
    fakeMillis += GROW_LIGHT_MIN_SWITCH_INTERVAL_MS;
    lastLightSuccess = fakeMillis;
    updateGrowLightControl();
    assert(relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    soilFailure("test");
    assert(controlMode == ControlMode::Manual);
    assert(!relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX));
    setup();
    assert(selectedCropId == CROP_TOMATO);
    assert(cropLightTargets[CROP_TOMATO - 1] == 6000);
    assert(cropLightTargets[CROP_CHAMOMILE - 1] == 7000);
}
