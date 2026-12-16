# SmartGarden – ESP32 Relay X8 Modbus

**Experimental firmware; not production-ready.** It controls the eight relays, monitors eight opto-isolated inputs and attempts to read an RS485 soil sensor. The board's RS485 pins and sensor readings have not been verified on the actual hardware. Do not connect a real pump until wiring, readings and safety behavior have been checked with a low-voltage test load.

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

### Experimental RS485 soil sensor

The code assumes GPIO 18 = RX, 19 = TX, 32 = DE/RE for the X8 board. **This mapping is unverified**; confirm it against the exact board schematic before powering a sensor. The old project used conflicting pins and baud rates.

The test configuration in `include/app_config.h` uses Modbus RTU slave 1, 4800 baud, 8N1, function 03, starting register 0, seven registers. It interprets them as moisture / 10, signed temperature / 10, EC, pH / 10, nitrogen, phosphorus and potassium, following the [ZTS-3002-TR series manual](https://robu-prod-media.s3.ap-south-1.amazonaws.com/uploads/2025/04/R224073R224074-ZTS-3002-TR-N01.pdf). Confirm the exact model and its configured baud rate and address. The manual describes N/P/K as derived or entered reference values, not verified direct laboratory measurements. Timeout, invalid frame, CRC mismatch or out-of-range moisture/pH marks the sensor offline; no simulated values are published.

Wire RS485 A to sensor A and B to sensor B. Power the sensor according to its own voltage and wiring documentation, not from A/B. Confirm polarity and signal reference against the sensor and board specifications.

### DHT22 air sensor on GPIO5

Connect DHT22 DATA to the ESP32 header marked G5/GPIO5, VCC to 3.3 V and GND to GND. For a bare sensor, connect a 4.7-10 kOhm pull-up between DATA and 3.3 V; a module may already contain it. Follow the sensor pin labels and do not use the 9-24 V supply or opto input terminals. GPIO5 is a boot strapping pin; verify reliable startup with the sensor connected on the exact board.

Air temperature and humidity are read every five seconds and have independent availability from the soil sensor. Failed or out-of-range DHT22 readings mark both air entities unavailable without publishing fabricated values. Air readings do not control relays in this firmware.

### BH1750 light sensor on I2C

Connect BH1750 SDA to GPIO21 and SCL to GPIO22. Supply the sensor at 3.3 V and connect GND to GND. The default I2C address is `0x23`; if the module uses address `0x5C`, set `BH1750_I2C_ADDRESS` in `include/app_config.h`.

The sensor is read every five seconds in continuous high-resolution mode. Valid illuminance is published in lux and an availability entity tracks I2C read failures independently of the soil and DHT22 sensors.

### Crop selection

The Home Assistant **Crop Profile** selector lists the 13 existing crop names. The selection is saved in ESP32 nonvolatile storage and restored after a reboot. It is for display only: selecting a crop does not change sensor thresholds or control any relay. If storage cannot be opened, the selector is unavailable; a failed write leaves the previous selection unchanged and is logged to Serial.

### Irrigation test

- On startup, all relays are commanded OFF and the mode is `MANUAL`.
- Select `AUTO` only after a valid soil reading. Relay 6 turns ON below 50% and OFF at or above 70%, retaining its state between thresholds.
- If the sensor fails in AUTO, relay 6 turns OFF and the mode switches to MANUAL. Re-enable AUTO explicitly after the sensor recovers.
- Relay 6 can be operated manually even when the sensor is offline. In AUTO, a relay 6 `OFF` command stops the pump and switches to MANUAL; other manual relay 6 commands are rejected.
- Relay 6 is switched off after 60 seconds continuously ON in either mode, with a latched pump timeout alarm. Send relay 6 `OFF` in MANUAL to clear it before starting again.

The 60-second limit is a software check, not an independent safety device: blocking network calls or hardware failure can delay or prevent shutdown. Use an independent hardware cutoff and protection appropriate for the pump. The MQTT relay state is the **commanded state**, not feedback from the relay contacts or the pump.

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
| `smartgarden/mode/set`, `smartgarden/mode/state` | Both | `MANUAL` / `AUTO` |
| `smartgarden/crop/set`, `smartgarden/crop/state` | Both | Crop name; state is retained |
| `smartgarden/crop/status` | Board → broker | Retained `online` if crop storage is available, otherwise `offline` |
| `smartgarden/pump/alarm` | Board → broker | Retained `ON` on timeout, otherwise `OFF` |
| `smartgarden/sensors/status` | Board → broker | Retained `online` / `offline` |
| `smartgarden/sensors/air/status` | Board → broker | DHT22 availability, independent of RS485 |
| `smartgarden/sensors/air_temp/state`, `smartgarden/sensors/air_humidity/state` | Board → broker | Valid air temperature in Celsius and humidity in percent |
| `smartgarden/sensors/light_lux/state` | Board → broker | BH1750 illuminance in lux |
| `smartgarden/sensors/light/status` | Board → broker | BH1750 availability, independent of other sensors |
| `smartgarden/sensors/soil_moisture/state` | Board → broker | Retained percentage, only when valid |
| `smartgarden/sensors/soil_temp/state`, `ph/state`, `ec/state`, `nitrogen/state`, `phosphorus/state`, `potassium/state` | Board → broker | Retained values, only when valid; all paths begin with `smartgarden/sensors/` |
| `smartgarden/diagnostics/wifi_rssi/state` | Board → broker | Wi-Fi signal strength in dBm |
| `smartgarden/diagnostics/uptime/state` | Board → broker | Seconds since startup |
| `smartgarden/diagnostics/free_heap/state` | Board → broker | Available heap memory in bytes |
| `smartgarden/status` | Board → broker | Retained `online` / `offline` |

Home Assistant automatically discovers the relay switches, inputs, sensor values, mode and fault indicators when `HA_DISCOVERY_ENABLED` is enabled. Sensor entities become unavailable on sensor failure. Do **not** publish retained commands: a broker can replay them after reconnect and the MQTT client cannot distinguish replayed commands.

The seven soil measurements are moisture, temperature, pH, EC, nitrogen, phosphorus and potassium. WiFi RSSI, Uptime and Free Heap are separate diagnostic entities published on MQTT connection and every 30 seconds; they remain available when the soil sensor fails. In Home Assistant, open the MQTT device's entity list to find diagnostic entities and add them to your dashboard if they are not shown automatically. Old Fan/Heater/Cooler entities are not used by this firmware; select Relay 1-8 instead.

Relay commands can also be sent manually, for example:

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
  soil_modbus.cpp    Experimental Modbus CRC and response decoding
  smartgarden.cpp    Network, input polling, RS485 and irrigation logic
platformio.ini       ESP32 Arduino build configuration
```

Only the firmware source files listed in `platformio.ini` are built. DHT22 on GPIO5 and BH1750 on I2C are read by the main firmware; the crop profile names are used for selection only. Older sensor manager, climate and zone modules are not integrated.

Run the host-side simulator (not a substitute for an ESP32 build or physical testing):

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Itest/host -Iinclude \
  test/host/test_firmware.cpp src/soil_modbus.cpp src/board_io.cpp \
  src/relay_manager.cpp src/garden_profile.cpp -o /tmp/smartgarden-host-tests
/tmp/smartgarden-host-tests
```
