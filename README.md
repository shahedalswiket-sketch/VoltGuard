# VoltGuard – ESP32 Hardware Node

ESP32 firmware for **VoltGuard**, a thermal-protection prototype. The board reads temperature and humidity from a DHT11/DHT22 sensor, sends the readings to a Node.js server, and cuts power through a relay when the temperature gets too high.

## Features
- Reads temperature & humidity (DHT11 / DHT22), read directly with a WiFi-safe routine — no DHT library needed
- Sends readings to the server every 3 s: `POST /api/sensors`
- Listens for cutoff commands from the server over WebSocket (`/ws`) and replies with an ack
- **Local protection:** cuts the relay on its own if the temperature reaches the threshold, even when WiFi/server is down
- **Latched cutoff:** relay stays OFF until the board is reset
- Green LED = power ON, Red LED = power cut, buzzer beeps on cutoff
- WiFi diagnostics in the Serial Monitor (network scan + reason for failure)

## Hardware
| Part | ESP32 pin |
|------|-----------|
| DHT11 / DHT22 data | GPIO 4 |
| Relay module | GPIO 26 |
| Buzzer | GPIO 14 |
| Green LED | GPIO 25 |
| Red LED | GPIO 27 |

Sensor powered from 3.3V / GND.

## Setup
1. Install the **ESP32** board package in Arduino IDE.
2. Install the libraries from Library Manager:
   - **WebSockets** by Markus Sattler (links2004)
   - **ArduinoJson** by Benoit Blanchon (v7)
3. In the `VoltGuard_ESP32` folder, copy `secrets.example.h` to `secrets.h` and fill in your WiFi name, password and the server's IP.
4. Open `VoltGuard_ESP32.ino`, select your ESP32 board and port, and upload.
5. Open the Serial Monitor at **115200** baud.

## Configuration
At the top of the sketch:
- `TEMP_THRESHOLD` – cutoff temperature (33 °C for the prototype; not a real safety limit)
- `DHT_TYPE` – `11` for DHT11, `22` for DHT22
- `RELAY_ACTIVE_LOW` – set to `true` if your relay module turns on with LOW

## Messages
Sensor reading (HTTP POST body):
```json
{ "temperature": 34.2, "humidity": 51.0 }
```
Cutoff command from server (WebSocket):
```json
{ "type": "command", "action": "cutoff", "reason": "High Temperature" }
```
Ack from ESP32:
```json
{ "type": "ack", "source": "hardware", "action": "cutoff", "relayStatus": "OFF" }
```

> ⚠️ This is a university prototype, not a certified safety device.
