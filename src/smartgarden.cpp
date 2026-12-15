#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <HardwareSerial.h>
#include <DHT.h>
#include <Wire.h>
#include <math.h>
#include <Preferences.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "board_io.h"
#include "crop_profiles.h"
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
constexpr char PUMP_ALARM_TOPIC[] = "smartgarden/pump/alarm";
constexpr char LIGHT_TARGET_STATE_TOPIC[] = "smartgarden/light/target/state";
constexpr char LIGHT_TARGET_COMMAND_TOPIC[] = "smartgarden/light/target/set";
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 10000;
constexpr unsigned long INPUT_SCAN_INTERVAL_MS = 10;
constexpr unsigned long INPUT_DEBOUNCE_MS = 40;
constexpr unsigned long DIAGNOSTIC_INTERVAL_MS = 30000;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
RelayManager relayManager;
Preferences cropPreferences;
HardwareSerial soilSerial(2);
DHT airDht(AIR_DHT_PIN, DHT22);
const float DEFAULT_CROP_LIGHT_TARGETS[TOTAL_CROPS] = {
    8000, 25000, 22000, 15000, 16000, 14000, 18000,
    14000, 25000, 12000, 18000, 12000, 16000
};
float cropLightTargets[TOTAL_CROPS] = {};
uint8_t selectedCropId = CROP_GINSENG;
bool cropPreferencesReady = false;
bool airValid = false;
float airTemperature = 0;
float airHumidity = 0;
unsigned long lastAirRead = 0;
bool lightValid = false;
float lightLux = 0;
unsigned long lastLightRead = 0;
unsigned long lastLightSuccess = 0;
unsigned long lastLightSwitch = 0;
bool lightHasSwitched = false;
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
void publishCropState();
void publishSoilReading();
void publishDiagnostics();
void publishAirReading();
void publishLightReading();
void setPump(bool on);
void setGrowLight(bool on);
void updateGrowLightControl();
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

void publishCropState()
{
    const CropProfile *profile = CropProfileStore::getCropById(selectedCropId);
    if (!profile) return;
    publishRetained(MQTT_TOPIC_CROP_STATE, profile->name);
    char value[24];
    snprintf(value, sizeof(value), "%.0f", cropLightTargets[selectedCropId - 1]);
    publishRetained(LIGHT_TARGET_STATE_TOPIC, value);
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
    publishCropState();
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
            lastLightSuccess = now;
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
    char payload[768];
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
    size_t used = 0;
    int written = snprintf(payload, sizeof(payload),
                           "{\"name\":\"Crop Profile\",\"unique_id\":\"smartgarden_crop\","
                           "\"state_topic\":\"%s\",\"command_topic\":\"%s\","
                           "\"availability_topic\":\"%s\",\"options\":[",
                           MQTT_TOPIC_CROP_STATE, MQTT_TOPIC_CROP_SELECT, MQTT_AVAILABILITY_TOPIC);
    if (written > 0 && static_cast<size_t>(written) < sizeof(payload))
    {
        used = static_cast<size_t>(written);
        for (uint8_t i = 0; i < cropCount; ++i)
        {
            written = snprintf(payload + used, sizeof(payload) - used, "%s\"%s\"",
                               i ? "," : "", crops[i].name);
            if (written < 0 || static_cast<size_t>(written) >= sizeof(payload) - used)
            {
                used = sizeof(payload);
                break;
            }
            used += static_cast<size_t>(written);
        }
        if (used < sizeof(payload))
        {
            written = snprintf(payload + used, sizeof(payload) - used, "],%s}", device);
            if (written >= 0 && static_cast<size_t>(written) < sizeof(payload) - used)
                publishRetained(HA_DISCOVERY_PREFIX "/select/smartgarden_crop/config", payload);
            else
                Serial.println("[MQTT] Crop discovery exceeds buffer");
        }
        else Serial.println("[MQTT] Crop options exceed buffer");
    }
    else Serial.println("[MQTT] Crop discovery exceeds buffer");

    snprintf(payload, sizeof(payload),
             "{\"name\":\"Grow light target\",\"unique_id\":\"smartgarden_light_target\","
             "\"state_topic\":\"%s\",\"command_topic\":\"%s\","
             "\"min\":500,\"max\":50000,\"step\":100,\"unit_of_measurement\":\"lx\","
             "\"availability_topic\":\"%s\",%s}",
             LIGHT_TARGET_STATE_TOPIC, LIGHT_TARGET_COMMAND_TOPIC, MQTT_AVAILABILITY_TOPIC, device);
    publishRetained(HA_DISCOVERY_PREFIX "/number/smartgarden_light_target/config", payload);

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
    char command[64];
    if (length == 0 || length >= sizeof(command))
    {
        Serial.println("[MQTT] Ignored invalid command length");
        return;
    }

    memcpy(command, payload, length);
    command[length] = '\0';

    if (strcmp(topic, MQTT_TOPIC_CROP_SELECT) == 0)
    {
        const CropProfile *profile = CropProfileStore::getCropByName(command);
        if (profile)
        {
            if (selectedCropId != profile->id && controlMode == ControlMode::Auto)
            {
                setPump(false);
                setGrowLight(false);
            }
            selectedCropId = profile->id;
            if (!cropPreferencesReady || cropPreferences.putUChar("crop", selectedCropId) != sizeof(uint8_t))
                Serial.println("[Crop] Could not persist selected crop");
        }
        publishCropState();
        return;
    }

    if (strcmp(topic, LIGHT_TARGET_COMMAND_TOPIC) == 0)
    {
        char *end = nullptr;
        const float target = strtof(command, &end);
        if (end == command || *end != '\0' || !isfinite(target) ||
            target < GROW_LIGHT_MIN_LUX || target > GROW_LIGHT_MAX_LUX)
        {
            Serial.println("[Light] Invalid target lux");
        }
        else
        {
            cropLightTargets[selectedCropId - 1] = target;
            char key[12];
            snprintf(key, sizeof(key), "lux%u", static_cast<unsigned>(selectedCropId));
            if (!cropPreferencesReady || cropPreferences.putFloat(key, target) != sizeof(float))
                Serial.println("[Light] Could not persist target lux");
        }
        publishCropState();
        return;
    }

    if (strcmp(topic, MODE_COMMAND_TOPIC) == 0)
    {
        if (strcmp(command, "MANUAL") == 0)
        {
            if (controlMode == ControlMode::Auto)
            {
                setPump(false);
                setGrowLight(false);
            }
            controlMode = ControlMode::Manual;
        }
        else if (strcmp(command, "AUTO") == 0 && soilValid && !pumpTimeout)
        {
            if (controlMode != ControlMode::Auto)
            {
                setPump(false);
                setGrowLight(false);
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
    if (relay == GROW_LIGHT_RELAY_INDEX && controlMode == ControlMode::Auto)
    {
        if (strcmp(command, "OFF") == 0 || strcmp(command, "0") == 0)
        {
            setPump(false);
            setGrowLight(false);
            controlMode = ControlMode::Manual;
            publishControlState();
        }
        else Serial.println("[Control] Grow light commands are rejected in AUTO; send OFF to stop");
        publishRelayState(relay);
        return;
    }
    if (relay == IRRIGATION_RELAY_INDEX)
    {
        if (strcmp(command, "OFF") == 0 || strcmp(command, "0") == 0)
        {
            if (controlMode == ControlMode::Auto) setGrowLight(false);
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
    if (!mqttClient.subscribe(MQTT_TOPIC_CROP_SELECT))
        Serial.printf("[MQTT] Subscribe failed: %s\n", MQTT_TOPIC_CROP_SELECT);
    if (!mqttClient.subscribe(LIGHT_TARGET_COMMAND_TOPIC))
        Serial.printf("[MQTT] Subscribe failed: %s\n", LIGHT_TARGET_COMMAND_TOPIC);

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

void setGrowLight(bool on)
{
    if (relayManager.getRelayState(GROW_LIGHT_RELAY_INDEX) == on) return;
    relayManager.setRelay(GROW_LIGHT_RELAY_INDEX, on);
    lastLightSwitch = millis();
    lightHasSwitched = true;
    publishRelayState(GROW_LIGHT_RELAY_INDEX);
}

void checkPumpTimeout()
{
    if (relayManager.getRelayState(IRRIGATION_RELAY_INDEX) &&
        millis() - pumpStartedAt >= SOIL_PUMP_MAX_ON_MS)
    {
        setPump(false);
        setGrowLight(false);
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
        setGrowLight(false);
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
    const CropProfile *profile = CropProfileStore::getCropById(selectedCropId);
    if (!profile)
    {
        setPump(false);
        return;
    }
    if (soil.moisture < profile->soilHumidity.min)
    {
        setPump(true);
    }
    else if (soil.moisture >= profile->soilHumidity.max)
    {
        setPump(false);
    }
}

void updateGrowLightControl()
{
    if (controlMode != ControlMode::Auto) return;
    struct tm now = {};
    if (!lightValid || millis() - lastLightSuccess > SENSOR_READ_INTERVAL + 2000UL ||
        !getLocalTime(&now, 1) || now.tm_hour < GROW_LIGHT_START_HOUR ||
        now.tm_hour >= GROW_LIGHT_END_HOUR)
    {
        setGrowLight(false);
        return;
    }
    const float target = cropLightTargets[selectedCropId - 1];
    if (lightHasSwitched && millis() - lastLightSwitch < GROW_LIGHT_MIN_SWITCH_INTERVAL_MS) return;
    if (lightLux < target) setGrowLight(true);
    else if (lightLux >= fminf(target * GROW_LIGHT_OFF_HYSTERESIS, 54000.0f)) setGrowLight(false);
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

    relayManager.begin();
    CropProfileStore::initialize();
    cropPreferencesReady = cropPreferences.begin("crop-control", false);
    if (!cropPreferencesReady) Serial.println("[Crop] Preferences unavailable; settings will not persist");
    selectedCropId = cropPreferencesReady ? cropPreferences.getUChar("crop", CROP_GINSENG) : CROP_GINSENG;
    if (selectedCropId < 1 || selectedCropId > TOTAL_CROPS)
    {
        Serial.println("[Crop] Invalid saved crop; using default");
        selectedCropId = CROP_GINSENG;
    }
    for (uint8_t i = 0; i < TOTAL_CROPS; ++i)
    {
        char key[12];
        snprintf(key, sizeof(key), "lux%u", static_cast<unsigned>(i) + 1U);
        float target = cropPreferencesReady ? cropPreferences.getFloat(key, DEFAULT_CROP_LIGHT_TARGETS[i])
                                            : DEFAULT_CROP_LIGHT_TARGETS[i];
        if (!isfinite(target) || target < GROW_LIGHT_MIN_LUX || target > GROW_LIGHT_MAX_LUX)
        {
            Serial.printf("[Light] Invalid saved target for crop %u; using default\n", static_cast<unsigned>(i) + 1U);
            target = DEFAULT_CROP_LIGHT_TARGETS[i];
        }
        cropLightTargets[i] = target;
    }
    configTime(7 * 3600, 0, "pool.ntp.org");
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
    updateGrowLightControl();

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
