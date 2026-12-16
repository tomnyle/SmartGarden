#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <HardwareSerial.h>
#include <DHT.h>
#include <Wire.h>
#include <Preferences.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "board_io.h"
#include "garden_profile.h"
#include "pins.h"
#include "relay_manager.h"
#include "soil_modbus.h"

namespace
{
constexpr char MQTT_ROOT[] = "smartgarden";
constexpr char MQTT_AVAILABILITY_TOPIC[] = "smartgarden/status";
constexpr char SOIL_STATUS_TOPIC[] = "smartgarden/sensors/status";
constexpr char AIR_STATUS_TOPIC[] = "smartgarden/sensors/air/status";
constexpr char LIGHT_STATUS_TOPIC[] = "smartgarden/sensors/light/status";
constexpr char MODE_STATE_TOPIC[] = "smartgarden/mode/state";
constexpr char MODE_COMMAND_TOPIC[] = "smartgarden/mode/set";
constexpr char CROP_STATE_TOPIC[] = "smartgarden/crop/state";
constexpr char CROP_COMMAND_TOPIC[] = "smartgarden/crop/set";
constexpr char CROP_STATUS_TOPIC[] = "smartgarden/crop/status";
constexpr char PUMP_ALARM_TOPIC[] = "smartgarden/pump/alarm";
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 10000;
constexpr unsigned long INPUT_SCAN_INTERVAL_MS = 10;
constexpr unsigned long INPUT_DEBOUNCE_MS = 40;
constexpr unsigned long DIAGNOSTIC_INTERVAL_MS = 30000;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
RelayManager relayManager;
HardwareSerial soilSerial(2);
DHT airDht(AIR_DHT_PIN, DHT22);
Preferences cropPreferences;
const CropProfile *selectedCrop = nullptr;
bool cropStorageAvailable = false;
bool airValid = false;
float airTemperature = 0;
float airHumidity = 0;
unsigned long lastAirRead = 0;
bool lightValid = false;
float lightLux = 0;
unsigned long lastLightRead = 0;
bool lightRequestPending = false;
unsigned long lightRequestTime = 0;

enum class ControlMode { Manual, Auto };
ControlMode controlMode = ControlMode::Manual;
bool soilValid = false;
bool pumpTimeout = false;
unsigned long pumpStartedAt = 0;
SoilReading soil = {};
bool soilRequestPending = false;
unsigned long soilRequestTime = 0;
unsigned long lastSoilRequest = 0;
unsigned long lastSoilSuccess = 0;
uint8_t soilFrame[19] = {};
unsigned soilFrameLength = 0;

uint8_t stableInputMask = 0;
uint8_t candidateInputMask = 0;
unsigned long inputCandidateSince[NUM_INPUTS] = {};
unsigned long lastInputScan = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long lastDiagnosticPublish = 0;

void publishControlState();
void publishSoilReading();
void publishDiagnostics();
void publishAirReading();
void publishLightReading();
void setPump(bool on);
void soilFailure(const char *reason);

void makeRelayTopic(char *topic, size_t topicSize, uint8_t relay, const char *suffix)
{
    snprintf(topic, topicSize, "%s/relay/%u/%s", MQTT_ROOT,
             static_cast<unsigned>(relay) + 1U, suffix);
}

void makeInputTopic(char *topic, size_t topicSize, uint8_t input)
{
    snprintf(topic, topicSize, "%s/input/%u/state", MQTT_ROOT,
             static_cast<unsigned>(input) + 1U);
}

void publishRetained(const char *topic, const char *payload)
{
    if (mqttClient.connected() && !mqttClient.publish(topic, payload, true))
    {
        Serial.printf("[MQTT] Publish failed: %s\n", topic);
    }
}

void publishRelayState(uint8_t relay)
{
    char topic[64];
    makeRelayTopic(topic, sizeof(topic), relay, "state");
    publishRetained(topic, relayManager.getRelayState(relay) ? "ON" : "OFF");
}

void publishInputState(uint8_t input)
{
    char topic[64];
    makeInputTopic(topic, sizeof(topic), input);
    const bool active = (stableInputMask & (1U << input)) != 0;
    publishRetained(topic, active ? "ON" : "OFF");
}

void publishAllStates()
{
    for (uint8_t relay = 0; relay < NUM_RELAYS; ++relay)
    {
        publishRelayState(relay);
    }
    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        publishInputState(input);
    }
    publishControlState();
    if (selectedCrop)
    {
        publishRetained(CROP_STATE_TOPIC, selectedCrop->name);
    }
    publishRetained(CROP_STATUS_TOPIC, cropStorageAvailable ? "online" : "offline");
    if (soilValid)
    {
        publishSoilReading();
    }
    publishDiagnostics();
    publishAirReading();
    publishLightReading();
}

void publishAirReading()
{
    if (airValid)
    {
        char value[24];
        snprintf(value, sizeof(value), "%.1f", airTemperature);
        publishRetained("smartgarden/sensors/air_temp/state", value);
        snprintf(value, sizeof(value), "%.1f", airHumidity);
        publishRetained("smartgarden/sensors/air_humidity/state", value);
    }
    publishRetained(AIR_STATUS_TOPIC, airValid ? "online" : "offline");
}

void publishLightReading()
{
    if (lightValid)
    {
        char value[24];
        snprintf(value, sizeof(value), "%.1f", lightLux);
        publishRetained(MQTT_TOPIC_LIGHT_INTENSITY, value);
    }
    publishRetained(LIGHT_STATUS_TOPIC, lightValid ? "online" : "offline");
}

void scanLightSensor()
{
    const unsigned long now = millis();
    if (lightRequestPending)
    {
        if (now - lightRequestTime < 180UL)
        {
            return;
        }
        if (Wire.requestFrom(BH1750_I2C_ADDRESS, 2U) != 2)
        {
            Serial.println("[BH1750] Read failed; light sensor unavailable");
            lightValid = false;
            lightRequestPending = false;
            publishLightReading();
            return;
        }
        const uint8_t first = Wire.read();
        const uint8_t second = Wire.read();
        lightRequestPending = false;

        const uint16_t raw = (static_cast<uint16_t>(first) << 8) | second;
        const float lux = static_cast<float>(raw) / 1.2f;
        lightValid = isfinite(lux) && lux >= 0.0f && lux <= 655350.0f;
        if (lightValid)
        {
            lightLux = lux;
        }
        else
        {
            Serial.println("[BH1750] Invalid light reading");
        }
        publishLightReading();
        return;
    }

    if (now - lastLightRead < SENSOR_READ_INTERVAL)
    {
        return;
    }
    lastLightRead = now;
    Wire.beginTransmission(BH1750_I2C_ADDRESS);
    Wire.write(0x10);
    if (Wire.endTransmission() != 0)
    {
        Serial.println("[BH1750] Sensor not responding; light sensor unavailable");
        lightValid = false;
        publishLightReading();
        return;
    }
    lightRequestTime = now;
    lightRequestPending = true;
}

void scanAirSensor()
{
    const unsigned long now = millis();
    if (now - lastAirRead < SENSOR_READ_INTERVAL)
    {
        return;
    }
    lastAirRead = now;
    const float temperature = airDht.readTemperature();
    const float humidity = airDht.readHumidity();
    airValid = isfinite(temperature) && isfinite(humidity) &&
               temperature >= -40.0f && temperature <= 80.0f &&
               humidity >= 0.0f && humidity <= 100.0f;
    if (airValid)
    {
        airTemperature = temperature;
        airHumidity = humidity;
    }
    else
    {
        Serial.println("[DHT22] Invalid reading on GPIO5; air sensors unavailable");
    }
    publishAirReading();
}

void publishDiagnostics()
{
    char value[24];
    snprintf(value, sizeof(value), "%ld", static_cast<long>(WiFi.RSSI()));
    publishRetained("smartgarden/diagnostics/wifi_rssi/state", value);
    snprintf(value, sizeof(value), "%lu", millis() / 1000UL);
    publishRetained("smartgarden/diagnostics/uptime/state", value);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(ESP.getFreeHeap()));
    publishRetained("smartgarden/diagnostics/free_heap/state", value);
    lastDiagnosticPublish = millis();
}

void publishControlState()
{
    publishRetained(MODE_STATE_TOPIC, controlMode == ControlMode::Auto ? "AUTO" : "MANUAL");
    publishRetained(PUMP_ALARM_TOPIC, pumpTimeout ? "ON" : "OFF");
    publishRetained(SOIL_STATUS_TOPIC, soilValid ? "online" : "offline");
}

void publishDiscovery()
{
    if (!HA_DISCOVERY_ENABLED)
    {
        return;
    }

    char configTopic[128];
    char payload[640];
    const char *device =
        "\"device\":{\"identifiers\":[\"" MQTT_DEVICE_ID
        "\"],\"manufacturer\":\"DIY\",\"model\":\"ESP32 Relay X8 Modbus\","
        "\"name\":\"" MQTT_DEVICE_NAME "\"}";

    for (uint8_t relay = 0; relay < NUM_RELAYS; ++relay)
    {
        snprintf(configTopic, sizeof(configTopic),
                 "%s/switch/smartgarden_relay_%u/config",
                 HA_DISCOVERY_PREFIX, static_cast<unsigned>(relay) + 1U);
        snprintf(payload, sizeof(payload),
                 "{\"name\":\"Relay %u\",\"unique_id\":\"smartgarden_relay_%u\","
                 "\"state_topic\":\"%s/relay/%u/state\","
                 "\"command_topic\":\"%s/relay/%u/set\","
                 "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                 "\"state_on\":\"ON\",\"state_off\":\"OFF\",%s,"
                 "\"availability_topic\":\"%s\"}",
                 static_cast<unsigned>(relay) + 1U,
                 static_cast<unsigned>(relay) + 1U, MQTT_ROOT,
                 static_cast<unsigned>(relay) + 1U, MQTT_ROOT,
                 static_cast<unsigned>(relay) + 1U, device,
                 MQTT_AVAILABILITY_TOPIC);
        publishRetained(configTopic, payload);
    }

    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        snprintf(configTopic, sizeof(configTopic),
                 "%s/binary_sensor/smartgarden_input_%u/config",
                 HA_DISCOVERY_PREFIX, static_cast<unsigned>(input) + 1U);
        snprintf(payload, sizeof(payload),
                 "{\"name\":\"Input %u\",\"unique_id\":\"smartgarden_input_%u\","
                 "\"state_topic\":\"%s/input/%u/state\","
                 "\"payload_on\":\"ON\",\"payload_off\":\"OFF\",%s,"
                 "\"availability_topic\":\"%s\"}",
                 static_cast<unsigned>(input) + 1U,
                 static_cast<unsigned>(input) + 1U, MQTT_ROOT,
                 static_cast<unsigned>(input) + 1U,
                 device, MQTT_AVAILABILITY_TOPIC);
        publishRetained(configTopic, payload);
    }

    snprintf(payload, sizeof(payload),
             "{\"name\":\"Control mode\",\"unique_id\":\"smartgarden_control_mode\","
             "\"state_topic\":\"%s\",\"command_topic\":\"%s\","
             "\"options\":[\"MANUAL\",\"AUTO\"],%s,"
             "\"availability_topic\":\"%s\"}",
             MODE_STATE_TOPIC, MODE_COMMAND_TOPIC, device, MQTT_AVAILABILITY_TOPIC);
    publishRetained(HA_DISCOVERY_PREFIX "/select/smartgarden_control_mode/config", payload);

    uint8_t cropCount = 0;
    const CropProfile *crops = CropProfileStore::getAllCrops(cropCount);
    char options[256] = {};
    size_t used = 0;
    bool optionsValid = true;
    for (uint8_t i = 0; i < cropCount; ++i)
    {
        const int written = snprintf(options + used, sizeof(options) - used,
                                     "%s\"%s\"", i ? "," : "", crops[i].name);
        if (written < 0 || static_cast<size_t>(written) >= sizeof(options) - used)
        {
            optionsValid = false;
            break;
        }
        used += static_cast<size_t>(written);
    }
    if (optionsValid)
    {
        const int written = snprintf(payload, sizeof(payload),
                 "{\"name\":\"Crop Profile\",\"unique_id\":\"smartgarden_crop\","
                 "\"state_topic\":\"%s\",\"command_topic\":\"%s\","
                 "\"options\":[%s],\"icon\":\"mdi:leaf\",%s,"
                 "\"availability\":[{\"topic\":\"%s\"},{\"topic\":\"%s\"}],"
                 "\"availability_mode\":\"all\"}",
                 CROP_STATE_TOPIC, CROP_COMMAND_TOPIC, options, device,
                 MQTT_AVAILABILITY_TOPIC, CROP_STATUS_TOPIC);
        if (written >= 0 && static_cast<size_t>(written) < sizeof(payload))
        {
            publishRetained(HA_DISCOVERY_PREFIX "/select/smartgarden_crop/config", payload);
        }
        else
        {
            Serial.println("[Crop] Discovery payload too large");
        }
    }
    else
    {
        Serial.println("[Crop] Discovery options too large");
    }

    snprintf(payload, sizeof(payload),
             "{\"name\":\"Pump timeout\",\"unique_id\":\"smartgarden_pump_timeout\","
             "\"state_topic\":\"%s\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
             "\"device_class\":\"problem\",%s,\"availability_topic\":\"%s\"}",
             PUMP_ALARM_TOPIC, device, MQTT_AVAILABILITY_TOPIC);
    publishRetained(HA_DISCOVERY_PREFIX "/binary_sensor/smartgarden_pump_timeout/config", payload);

    snprintf(payload, sizeof(payload),
             "{\"name\":\"Soil sensor fault\",\"unique_id\":\"smartgarden_soil_fault\","
             "\"state_topic\":\"%s\",\"payload_on\":\"offline\","
             "\"payload_off\":\"online\",\"device_class\":\"problem\",%s,"
             "\"availability_topic\":\"%s\"}", SOIL_STATUS_TOPIC, device,
             MQTT_AVAILABILITY_TOPIC);
    publishRetained(HA_DISCOVERY_PREFIX "/binary_sensor/smartgarden_soil_fault/config", payload);

    struct SensorDiscovery
    {
        const char *id;
        const char *name;
        const char *unit;
    };
    const SensorDiscovery sensors[] = {
        {"soil_moisture", "Soil moisture", "%"},
        {"soil_temp", "Soil temperature", "°C"},
        {"ph", "Soil pH", ""},
        {"ec", "Soil EC", "µS/cm"},
        {"nitrogen", "Soil nitrogen", "mg/kg"},
        {"phosphorus", "Soil phosphorus", "mg/kg"},
        {"potassium", "Soil potassium", "mg/kg"}
    };
    for (const SensorDiscovery &sensor : sensors)
    {
        snprintf(configTopic, sizeof(configTopic), "%s/sensor/smartgarden_%s/config",
                 HA_DISCOVERY_PREFIX, sensor.id);
        snprintf(payload, sizeof(payload),
                 "{\"name\":\"%s\",\"unique_id\":\"smartgarden_%s\","
                 "\"state_topic\":\"smartgarden/sensors/%s/state\","
                 "\"unit_of_measurement\":\"%s\",\"state_class\":\"measurement\",%s,"
                 "\"availability\":[{\"topic\":\"%s\"},{\"topic\":\"%s\"}],"
                 "\"availability_mode\":\"all\"}",
                 sensor.name, sensor.id, sensor.id, sensor.unit, device,
                 MQTT_AVAILABILITY_TOPIC, SOIL_STATUS_TOPIC);
        publishRetained(configTopic, payload);
    }

    const SensorDiscovery airSensors[] = {
        {"air_temp", "Air temperature", "°C"},
        {"air_humidity", "Air humidity", "%"}
    };
    for (const SensorDiscovery &sensor : airSensors)
    {
        snprintf(configTopic, sizeof(configTopic), "%s/sensor/smartgarden_%s/config",
                 HA_DISCOVERY_PREFIX, sensor.id);
        snprintf(payload, sizeof(payload),
                 "{\"name\":\"%s\",\"unique_id\":\"smartgarden_%s\","
                 "\"state_topic\":\"smartgarden/sensors/%s/state\","
                 "\"unit_of_measurement\":\"%s\",\"state_class\":\"measurement\",%s,"
                 "\"availability\":[{\"topic\":\"%s\"},{\"topic\":\"%s\"}],"
                 "\"availability_mode\":\"all\"}",
                 sensor.name, sensor.id, sensor.id, sensor.unit, device,
                 MQTT_AVAILABILITY_TOPIC, AIR_STATUS_TOPIC);
        publishRetained(configTopic, payload);
    }

    snprintf(configTopic, sizeof(configTopic),
             "%s/sensor/smartgarden_light_lux/config", HA_DISCOVERY_PREFIX);
    snprintf(payload, sizeof(payload),
             "{\"name\":\"Light intensity\",\"unique_id\":\"smartgarden_light_lux\","
             "\"state_topic\":\"%s\",\"unit_of_measurement\":\"lx\","
             "\"device_class\":\"illuminance\",\"state_class\":\"measurement\",%s,"
             "\"availability\":[{\"topic\":\"%s\"},{\"topic\":\"%s\"}],"
             "\"availability_mode\":\"all\"}",
             MQTT_TOPIC_LIGHT_INTENSITY, device,
             MQTT_AVAILABILITY_TOPIC, LIGHT_STATUS_TOPIC);
    publishRetained(configTopic, payload);

    struct DiagnosticDiscovery
    {
        const char *id;
        const char *name;
        const char *unit;
        const char *deviceClass;
    };
    const DiagnosticDiscovery diagnostics[] = {
        {"wifi_rssi", "WiFi RSSI", "dBm", "signal_strength"},
        {"uptime", "Uptime", "s", "duration"},
        {"free_heap", "Free Heap", "B", "data_size"}
    };
    for (const DiagnosticDiscovery &diagnostic : diagnostics)
    {
        snprintf(configTopic, sizeof(configTopic), "%s/sensor/smartgarden_%s/config",
                 HA_DISCOVERY_PREFIX, diagnostic.id);
        snprintf(payload, sizeof(payload),
                 "{\"name\":\"%s\",\"unique_id\":\"smartgarden_%s\","
                 "\"state_topic\":\"smartgarden/diagnostics/%s/state\","
                 "\"unit_of_measurement\":\"%s\",\"device_class\":\"%s\","
                 "\"state_class\":\"measurement\",\"entity_category\":\"diagnostic\",%s,"
                 "\"availability_topic\":\"%s\"}",
                 diagnostic.name, diagnostic.id, diagnostic.id, diagnostic.unit,
                 diagnostic.deviceClass, device, MQTT_AVAILABILITY_TOPIC);
        publishRetained(configTopic, payload);
    }
}

void mqttCallback(char *topic, byte *payload, unsigned int length)
{
    char command[32];
    if (length == 0 || length >= sizeof(command) || memchr(payload, '\0', length))
    {
        Serial.println("[MQTT] Ignored invalid command length");
        return;
    }

    memcpy(command, payload, length);
    command[length] = '\0';

    if (strcmp(topic, CROP_COMMAND_TOPIC) == 0)
    {
        const CropProfile *crop = CropProfileStore::getCropByName(command);
        if (crop && selectedCrop && crop->id != selectedCrop->id)
        {
            if (cropStorageAvailable && cropPreferences.putUChar("crop_id", crop->id) == 1)
            {
                selectedCrop = crop;
            }
            else
            {
                Serial.println("[Crop] Failed to save selection");
            }
        }
        if (selectedCrop)
        {
            publishRetained(CROP_STATE_TOPIC, selectedCrop->name);
        }
        return;
    }

    if (strcmp(topic, MODE_COMMAND_TOPIC) == 0)
    {
        if (strcmp(command, "MANUAL") == 0)
        {
            if (controlMode == ControlMode::Auto)
            {
                setPump(false);
            }
            controlMode = ControlMode::Manual;
        }
        else if (strcmp(command, "AUTO") == 0 && soilValid && !pumpTimeout)
        {
            if (controlMode != ControlMode::Auto)
            {
                setPump(false);
            }
            controlMode = ControlMode::Auto;
        }
        else
        {
            Serial.println("[Control] AUTO requires a valid soil reading and no pump timeout");
        }
        publishControlState();
        return;
    }

    unsigned int relayNumber = 0;
    char trailingCharacter = '\0';
    if (sscanf(topic, "smartgarden/relay/%u/set%c",
               &relayNumber, &trailingCharacter) != 1 ||
        relayNumber == 0 || relayNumber > NUM_RELAYS)
    {
        return;
    }

    const uint8_t relay = static_cast<uint8_t>(relayNumber - 1);
    if (relay == IRRIGATION_RELAY_INDEX)
    {
        if (strcmp(command, "OFF") == 0 || strcmp(command, "0") == 0)
        {
            controlMode = ControlMode::Manual;
            setPump(false);
            pumpTimeout = false;
            publishControlState();
        }
        else if (controlMode != ControlMode::Manual || pumpTimeout)
        {
            Serial.println("[Control] Pump manual command rejected in AUTO or during timeout alarm");
        }
        else if (strcmp(command, "ON") == 0 || strcmp(command, "1") == 0)
        {
            setPump(true);
        }
        else if (strcmp(command, "TOGGLE") == 0)
        {
            setPump(!relayManager.getRelayState(relay));
        }
        else
        {
            Serial.println("[Control] Invalid pump command");
        }
        publishRelayState(relay);
        return;
    }

    if (strcmp(command, "ON") == 0 || strcmp(command, "1") == 0)
    {
        relayManager.setRelay(relay, true);
    }
    else if (strcmp(command, "OFF") == 0 || strcmp(command, "0") == 0)
    {
        relayManager.setRelay(relay, false);
    }
    else if (strcmp(command, "TOGGLE") == 0)
    {
        relayManager.toggleRelay(relay);
    }
    else
    {
        Serial.printf("[MQTT] Ignored unsupported command for relay %u\n", relayNumber);
        return;
    }

    publishRelayState(relay);
}

void connectMqtt()
{
    const bool hasCredentials =
        MQTT_USERNAME[0] != '\0' || MQTT_PASSWORD[0] != '\0';
    bool connected = false;

    if (hasCredentials)
    {
        connected = mqttClient.connect(
            MQTT_DEVICE_ID, MQTT_USERNAME, MQTT_PASSWORD,
            MQTT_AVAILABILITY_TOPIC, 0, true, "offline");
    }
    else
    {
        connected = mqttClient.connect(
            MQTT_DEVICE_ID, MQTT_AVAILABILITY_TOPIC, 0, true, "offline");
    }

    if (!connected)
    {
        Serial.printf("[MQTT] Connection failed, state=%d\n", mqttClient.state());
        return;
    }

    Serial.println("[MQTT] Connected");
    publishRetained(MQTT_AVAILABILITY_TOPIC, "online");

    for (uint8_t relay = 0; relay < NUM_RELAYS; ++relay)
    {
        char commandTopic[64];
        makeRelayTopic(commandTopic, sizeof(commandTopic), relay, "set");
        if (!mqttClient.subscribe(commandTopic))
        {
            Serial.printf("[MQTT] Subscribe failed: %s\n", commandTopic);
        }
    }
    if (!mqttClient.subscribe(MODE_COMMAND_TOPIC))
    {
        Serial.printf("[MQTT] Subscribe failed: %s\n", MODE_COMMAND_TOPIC);
    }
    if (!mqttClient.subscribe(CROP_COMMAND_TOPIC))
    {
        Serial.printf("[MQTT] Subscribe failed: %s\n", CROP_COMMAND_TOPIC);
    }

    publishDiscovery();
    publishAllStates();
}

void setPump(bool on)
{
    const bool wasOn = relayManager.getRelayState(IRRIGATION_RELAY_INDEX);
    if (wasOn == on)
    {
        return;
    }
    if (on)
    {
        pumpStartedAt = millis();
    }
    relayManager.setRelay(IRRIGATION_RELAY_INDEX, on);
    publishRelayState(IRRIGATION_RELAY_INDEX);
}

void checkPumpTimeout()
{
    if (relayManager.getRelayState(IRRIGATION_RELAY_INDEX) &&
        millis() - pumpStartedAt >= SOIL_PUMP_MAX_ON_MS)
    {
        setPump(false);
        controlMode = ControlMode::Manual;
        pumpTimeout = true;
        Serial.println("[Control] Pump timeout; send relay 6 OFF to clear alarm");
        publishControlState();
    }
}

void publishSoilReading()
{
    char value[24];
    struct SoilValue
    {
        const char *topic;
        float value;
        unsigned precision;
    };
    const SoilValue values[] = {
        {"smartgarden/sensors/soil_moisture/state", soil.moisture, 1},
        {"smartgarden/sensors/soil_temp/state", soil.temperature, 1},
        {"smartgarden/sensors/ph/state", soil.ph, 1},
        {"smartgarden/sensors/ec/state", static_cast<float>(soil.ec), 0},
        {"smartgarden/sensors/nitrogen/state", static_cast<float>(soil.nitrogen), 0},
        {"smartgarden/sensors/phosphorus/state", static_cast<float>(soil.phosphorus), 0},
        {"smartgarden/sensors/potassium/state", static_cast<float>(soil.potassium), 0}
    };
    for (const SoilValue &item : values)
    {
        snprintf(value, sizeof(value), "%.*f", static_cast<int>(item.precision), item.value);
        publishRetained(item.topic, value);
    }
}

void soilFailure(const char *reason)
{
    Serial.printf("[RS485] Soil sensor unavailable: %s\n", reason);
    soilValid = false;
    if (controlMode == ControlMode::Auto)
    {
        setPump(false);
        controlMode = ControlMode::Manual;
    }
    publishControlState();
}

void scanSoilSensor()
{
    const unsigned long now = millis();
    if (soilValid && now - lastSoilSuccess > SENSOR_READ_INTERVAL + RS485_READ_TIMEOUT + 1000UL)
    {
        soilFailure("stale data");
    }

    if (soilRequestPending)
    {
        while (soilSerial.available() && soilFrameLength < sizeof(soilFrame))
        {
            soilFrame[soilFrameLength++] = static_cast<uint8_t>(soilSerial.read());
        }
        if (soilFrameLength == sizeof(soilFrame))
        {
            soilRequestPending = false;
            SoilReading decoded;
            if (!decodeSoilResponse(soilFrame, soilFrameLength, SOIL_MODBUS_SLAVE_ID, decoded))
            {
                soilFailure("invalid frame, CRC, or measurement");
                return;
            }
            soil = decoded;
            soilValid = true;
            lastSoilSuccess = now;
            publishSoilReading();
            publishControlState();
            Serial.printf("[RS485] Soil moisture %.1f%%\n", soil.moisture);
        }
        else if (now - soilRequestTime >= RS485_READ_TIMEOUT)
        {
            soilRequestPending = false;
            soilFailure("response timeout or incomplete frame");
        }
        return;
    }

    if (now - lastSoilRequest < SENSOR_READ_INTERVAL)
    {
        return;
    }
    lastSoilRequest = now;
    while (soilSerial.available())
    {
        soilSerial.read();
    }
    uint8_t request[] = {SOIL_MODBUS_SLAVE_ID, 3, 0, 0, 0, 7, 0, 0};
    const uint16_t crc = modbusCrc(request, 6);
    request[6] = static_cast<uint8_t>(crc);
    request[7] = static_cast<uint8_t>(crc >> 8);

    digitalWrite(SOIL_RS485_DE_PIN, HIGH);
    soilSerial.write(request, sizeof(request));
    soilSerial.flush();
    digitalWrite(SOIL_RS485_DE_PIN, LOW);
    soilFrameLength = 0;
    soilRequestTime = millis();
    soilRequestPending = true;
}

void updateAutoControl()
{
    if (controlMode != ControlMode::Auto || !soilValid || pumpTimeout)
    {
        return;
    }
    if (soil.moisture < SOIL_MOISTURE_ON_PERCENT)
    {
        setPump(true);
    }
    else if (soil.moisture >= SOIL_MOISTURE_OFF_PERCENT)
    {
        setPump(false);
    }
}

void scanInputs()
{
    const unsigned long now = millis();
    if (now - lastInputScan < INPUT_SCAN_INTERVAL_MS)
    {
        return;
    }
    lastInputScan = now;

    const uint8_t sampleMask = boardReadInputMask();
    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        const uint8_t bit = static_cast<uint8_t>(1U << input);
        const bool sample = (sampleMask & bit) != 0;
        const bool candidate = (candidateInputMask & bit) != 0;
        const bool stable = (stableInputMask & bit) != 0;

        if (sample != candidate)
        {
            candidateInputMask = sample
                ? static_cast<uint8_t>(candidateInputMask | bit)
                : static_cast<uint8_t>(candidateInputMask & ~bit);
            inputCandidateSince[input] = now;
        }
        else if (candidate != stable &&
                 now - inputCandidateSince[input] >= INPUT_DEBOUNCE_MS)
        {
            stableInputMask = candidate
                ? static_cast<uint8_t>(stableInputMask | bit)
                : static_cast<uint8_t>(stableInputMask & ~bit);
            Serial.printf("[Input] Input %u -> %s\n",
                          static_cast<unsigned>(input) + 1U,
                          candidate ? "ON" : "OFF");
            publishInputState(input);
        }
    }
}
} // namespace

void setup()
{
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[SmartGarden] ESP32 Relay X8 startup");

    cropStorageAvailable = cropPreferences.begin("smartgarden", false);
    if (!cropStorageAvailable)
    {
        Serial.println("[Crop] Failed to open storage; selection cannot be saved");
    }
    const uint8_t cropId = cropStorageAvailable ? cropPreferences.getUChar("crop_id", 1) : 1;
    selectedCrop = CropProfileStore::getCropById(cropId);
    if (!selectedCrop)
    {
        Serial.println("[Crop] Invalid saved selection; using first profile");
        selectedCrop = CropProfileStore::getCropById(1);
    }

    relayManager.begin();
    airDht.begin();
    Wire.begin(LIGHT_I2C_SDA_PIN, LIGHT_I2C_SCL_PIN);
    stableInputMask = boardReadInputMask();
    candidateInputMask = stableInputMask;
    const unsigned long now = millis();
    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        inputCandidateSince[input] = now;
    }

    pinMode(SOIL_RS485_DE_PIN, OUTPUT);
    digitalWrite(SOIL_RS485_DE_PIN, LOW);
    soilSerial.begin(RS485_BAUD_RATE, SERIAL_8N1, SOIL_RS485_RX_PIN, SOIL_RS485_TX_PIN);
    Serial.println("[RS485] Experimental X8 pinout; ZTS-3002 soil register map");

    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setCallback(mqttCallback);
    mqttClient.setKeepAlive(30);
    mqttClient.setSocketTimeout(1);
    if (!mqttClient.setBufferSize(MQTT_BUFFER_SIZE))
    {
        Serial.println("[MQTT] Could not allocate the configured packet buffer");
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastWifiAttempt = millis();
    Serial.println("[WiFi] Connecting");
}

void loop()
{
    checkPumpTimeout();
    scanSoilSensor();
    updateAutoControl();
    scanInputs();
    scanAirSensor();
    scanLightSensor();

    const unsigned long now = millis();
    if (WiFi.status() != WL_CONNECTED &&
        now - lastWifiAttempt >= WIFI_RETRY_INTERVAL_MS)
    {
        lastWifiAttempt = now;
        WiFi.reconnect();
    }

    if (WiFi.status() == WL_CONNECTED && !mqttClient.connected() &&
        now - lastMqttAttempt >= MQTT_RECONNECT_INTERVAL)
    {
        lastMqttAttempt = now;
        connectMqtt();
    }

    if (mqttClient.connected())
    {
        mqttClient.loop();
        if (millis() - lastDiagnosticPublish >= DIAGNOSTIC_INTERVAL_MS)
        {
            publishDiagnostics();
        }
    }

    delay(1);
}
