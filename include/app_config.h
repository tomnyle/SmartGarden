#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdint.h>
#include <time.h>

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#define APP_VERSION "1.0.0"
#define APP_NAME "SmartGarden"
#define DEBUG_MODE 1

#ifndef WIFI_SSID
#define WIFI_SSID "YOUR_WIFI_SSID"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#endif
#define WIFI_TIMEOUT 20000

// ==================== HOME ASSISTANT MQTT DISCOVERY ====================
#define HA_DISCOVERY_PREFIX "homeassistant"
#define HA_DISCOVERY_ENABLED true

// MQTT Device Configuration
#define MQTT_DEVICE_ID "smartgarden_esp32"
#define MQTT_DEVICE_NAME "Smart Garden"

// Home Assistant MQTT Broker
#ifndef MQTT_BROKER
#define MQTT_BROKER "192.168.1.100"
#endif
#define MQTT_PORT 1883
#ifndef MQTT_USERNAME
#define MQTT_USERNAME ""
#endif
#ifndef MQTT_PASSWORD
#define MQTT_PASSWORD ""
#endif
#define MQTT_RECONNECT_INTERVAL 5000
#define MQTT_BUFFER_SIZE 1024

// ==================== MQTT TOPICS (Home Assistant Format) ====================
// Sensor Topics - State
#define MQTT_TOPIC_AIR_TEMP HA_DISCOVERY_PREFIX "/sensor/smartgarden_air_temp/state"
#define MQTT_TOPIC_AIR_HUMIDITY HA_DISCOVERY_PREFIX "/sensor/smartgarden_air_humidity/state"
#define MQTT_TOPIC_SOIL_MOISTURE HA_DISCOVERY_PREFIX "/sensor/smartgarden_soil_moisture/state"
#define MQTT_TOPIC_SOIL_TEMP HA_DISCOVERY_PREFIX "/sensor/smartgarden_soil_temp/state"
#define MQTT_TOPIC_PH HA_DISCOVERY_PREFIX "/sensor/smartgarden_ph/state"
#define MQTT_TOPIC_EC HA_DISCOVERY_PREFIX "/sensor/smartgarden_ec/state"
#define MQTT_TOPIC_NITROGEN HA_DISCOVERY_PREFIX "/sensor/smartgarden_nitrogen/state"
#define MQTT_TOPIC_PHOSPHORUS HA_DISCOVERY_PREFIX "/sensor/smartgarden_phosphorus/state"
#define MQTT_TOPIC_POTASSIUM HA_DISCOVERY_PREFIX "/sensor/smartgarden_potassium/state"
#define MQTT_TOPIC_LIGHT_INTENSITY "smartgarden/sensors/light_lux/state"

// Relay/Switch Topics - State & Command
#define MQTT_TOPIC_FAN HA_DISCOVERY_PREFIX "/switch/smartgarden_fan/state"
#define MQTT_TOPIC_HEATER HA_DISCOVERY_PREFIX "/switch/smartgarden_heater/state"
#define MQTT_TOPIC_COOLER HA_DISCOVERY_PREFIX "/switch/smartgarden_cooler/state"
#define MQTT_TOPIC_HUMIDIFIER HA_DISCOVERY_PREFIX "/switch/smartgarden_humidifier/state"
#define MQTT_TOPIC_DEHUMIDIFIER HA_DISCOVERY_PREFIX "/switch/smartgarden_dehumidifier/state"
#define MQTT_TOPIC_IRRIGATION HA_DISCOVERY_PREFIX "/switch/smartgarden_irrigation/state"

#define MQTT_TOPIC_CONTROL_FAN HA_DISCOVERY_PREFIX "/switch/smartgarden_fan/command"
#define MQTT_TOPIC_CONTROL_HEATER HA_DISCOVERY_PREFIX "/switch/smartgarden_heater/command"
#define MQTT_TOPIC_CONTROL_COOLER HA_DISCOVERY_PREFIX "/switch/smartgarden_cooler/command"
#define MQTT_TOPIC_CONTROL_HUMIDIFIER HA_DISCOVERY_PREFIX "/switch/smartgarden_humidifier/command"
#define MQTT_TOPIC_CONTROL_DEHUMIDIFIER HA_DISCOVERY_PREFIX "/switch/smartgarden_dehumidifier/command"
#define MQTT_TOPIC_CONTROL_IRRIGATION HA_DISCOVERY_PREFIX "/switch/smartgarden_irrigation/command"

// Status & Crop Select
#define MQTT_TOPIC_STATUS HA_DISCOVERY_PREFIX "/switch/smartgarden_status/state"
#define MQTT_TOPIC_CROP_SELECT HA_DISCOVERY_PREFIX "/select/smartgarden_crop/command"
#define MQTT_TOPIC_CROP_STATE HA_DISCOVERY_PREFIX "/select/smartgarden_crop/state"

// ==================== SENSOR CONFIGURATION ====================
#define SENSOR_READ_INTERVAL 5000
#define DHT_READ_TIMEOUT 2000
#define AIR_DHT_PIN 5
#define LIGHT_I2C_SDA_PIN 21
#define LIGHT_I2C_SCL_PIN 22
#define BH1750_I2C_ADDRESS 0x23
#define BH1750_READ_TIMEOUT 200
#define RS485_BAUD_RATE 4800
#define RS485_READ_TIMEOUT 1000
// Experimental X8 RS485 pinout; verify against the exact board revision.
#define SOIL_RS485_RX_PIN 18
#define SOIL_RS485_TX_PIN 19
#define SOIL_RS485_DE_PIN 32
#define SOIL_MODBUS_SLAVE_ID 1
#define SOIL_MOISTURE_ON_PERCENT 50.0f
#define SOIL_MOISTURE_OFF_PERCENT 70.0f
#define SOIL_PUMP_MAX_ON_MS 60000UL
#define GROW_LIGHT_RELAY_INDEX 7
#define GROW_LIGHT_START_HOUR 6
#define GROW_LIGHT_END_HOUR 20
#define GROW_LIGHT_MIN_LUX 500.0f
#define GROW_LIGHT_MAX_LUX 50000.0f
#define GROW_LIGHT_OFF_HYSTERESIS 1.10f
#define GROW_LIGHT_MIN_SWITCH_INTERVAL_MS 60000UL

// ==================== CLIMATE CONTROL ====================
#define CLIMATE_CONTROL_INTERVAL 10000
#define CLIMATE_FAN_RELAY_INDEX 0
#define CLIMATE_HEATER_RELAY_INDEX 1
#define CLIMATE_COOLER_RELAY_INDEX 2
#define CLIMATE_HUMIDIFIER_RELAY_INDEX 3
#define CLIMATE_DEHUMIDIFIER_RELAY_INDEX 4

// ==================== IRRIGATION CONTROL ====================
#define IRRIGATION_RELAY_INDEX 5
#define IRRIGATION_MAX_DURATION 3600000
#define IRRIGATION_CHECK_INTERVAL 1000

// ==================== LOGGING ====================
#define LOG_INTERVAL 60000
#define LOG_BUFFER_SIZE 256

// ==================== ZONES ====================
#define MAX_ZONES 4
#define ZONE_CONTROL_INTERVAL 10000

// ==================== MQTT PUBLISH INTERVALS ====================
#define PUBLISH_SENSOR_INTERVAL 5000
#define PUBLISH_STATUS_INTERVAL 30000

// ==================== ALERT THRESHOLDS ====================
#define TEMP_CRITICAL_LOW -10.0f
#define TEMP_CRITICAL_HIGH 50.0f
#define HUMIDITY_CRITICAL_HIGH 100.0f
#define HUMIDITY_CRITICAL_LOW 0.0f

#endif
