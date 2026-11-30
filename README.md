# SmartGarden – ESP32 Relay X8 Modbus

Firmware for the **ESP32_Relay_X8_Modbus** board shown in the project photo. It controls the board's eight relays and monitors its eight opto-isolated inputs. Relays and input states are exposed through MQTT and Home Assistant MQTT discovery.

## Board I/O

The X8 board does not connect each relay to a separate ESP32 GPIO. Its relays and inputs use 74HC595/74HC165 shift registers on a shared bus:

| ESP32 GPIO | Board function |
| --- | --- |
| 13 | Shift-register output enable (active low) |
| 25 | Shared latch |
| 26 | Shared clock |
| 33 | Relay shift-register data |
| 27 | Input shift-register data |

Firmware initializes every relay to **OFF**. Relay numbers in MQTT and Home Assistant are 1–8, matching the PCB labels. Input 1–8 states are debounced and reported as `ON` when active, `OFF` otherwise.

The board is powered from its marked 9–24 V DC input. Check the board/sensor specifications and wiring before connecting external signals. Relay contacts can switch hazardous voltages; disconnect power while wiring and use suitable enclosures and protection.

## Build and configure

1. Install PlatformIO.
2. Copy `include/secrets.example.h` to `include/secrets.h` and set your Wi-Fi and MQTT broker details. The local secrets file is ignored by Git.
3. Build and flash:

   ```sh
   pio run -e esp32dev
   pio run -e esp32dev -t upload
   pio device monitor
   ```

The serial monitor uses 115200 baud. MQTT username and password may be left empty if the broker does not require authentication. Do not commit `include/secrets.h`; rotate any credentials that were previously stored in source files.

## MQTT topics

| Topic | Direction | Payload |
| --- | --- | --- |
| `smartgarden/relay/1/state` … `smartgarden/relay/8/state` | Board → broker | Retained `ON` / `OFF` |
| `smartgarden/relay/1/set` … `smartgarden/relay/8/set` | Broker → board | `ON`, `OFF`, `TOGGLE`, `1`, or `0` |
| `smartgarden/input/1/state` … `smartgarden/input/8/state` | Board → broker | Retained `ON` / `OFF` |
| `smartgarden/status` | Board → broker | Retained `online` / `offline` |

Home Assistant automatically discovers eight switches and eight binary sensors when `HA_DISCOVERY_ENABLED` is enabled. Relay commands can also be sent manually, for example:

```sh
mosquitto_pub -h 192.168.1.100 -t smartgarden/relay/1/set -m ON
```

## Project layout

```text
include/
  app_config.h       Application and MQTT settings
  board_io.h         Shift-register board I/O interface
  pins.h             ESP32_Relay_X8_Modbus pin and input-bit map
  relay_manager.h    Relay state manager
  secrets.example.h  Local Wi-Fi/MQTT configuration template
src/
  board_io.cpp       74HC595 relay output and 74HC165 input handling
  relay_manager.cpp  Eight-relay control
  smartgarden.cpp    Wi-Fi, MQTT, Home Assistant discovery and input polling
platformio.ini       ESP32 Arduino build configuration
```

The RS485 terminals are not used by this firmware. A soil sensor or other Modbus device needs its model, baud rate, slave address and register map before it can be integrated safely.
