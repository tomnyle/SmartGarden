#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "board_io.h"
#include "pins.h"
#include "relay_manager.h"

namespace
{
constexpr char MQTT_ROOT[] = "smartgarden";
constexpr char MQTT_AVAILABILITY_TOPIC[] = "smartgarden/status";
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 10000;
constexpr unsigned long INPUT_SCAN_INTERVAL_MS = 10;
constexpr unsigned long INPUT_DEBOUNCE_MS = 40;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
RelayManager relayManager;

uint8_t stableInputMask = 0;
uint8_t candidateInputMask = 0;
unsigned long inputCandidateSince[NUM_INPUTS] = {};
unsigned long lastInputScan = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;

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
}

void publishDiscovery()
{
    if (!HA_DISCOVERY_ENABLED)
    {
        return;
    }

    char configTopic[128];
    char payload[512];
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
}

void mqttCallback(char *topic, byte *payload, unsigned int length)
{
    char command[16];
    if (length == 0 || length >= sizeof(command))
    {
        Serial.println("[MQTT] Ignored invalid relay command length");
        return;
    }

    memcpy(command, payload, length);
    command[length] = '\0';

    unsigned int relayNumber = 0;
    char trailingCharacter = '\0';
    if (sscanf(topic, "smartgarden/relay/%u/set%c",
               &relayNumber, &trailingCharacter) != 1 ||
        relayNumber == 0 || relayNumber > NUM_RELAYS)
    {
        return;
    }

    const uint8_t relay = static_cast<uint8_t>(relayNumber - 1);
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

    publishDiscovery();
    publishAllStates();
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
    stableInputMask = boardReadInputMask();
    candidateInputMask = stableInputMask;
    const unsigned long now = millis();
    for (uint8_t input = 0; input < NUM_INPUTS; ++input)
    {
        inputCandidateSince[input] = now;
    }

    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setCallback(mqttCallback);
    mqttClient.setKeepAlive(30);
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
    }

    scanInputs();
    delay(1);
}
