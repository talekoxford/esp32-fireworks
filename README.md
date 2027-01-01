# ESP32 Fireworks Igniter Controller

Web app served by an ESP32 DevKit V1 (classic ESP32-WROOM-32). **8 channel relays** fire 8 igniters, and a **master relay** in series acts as the safety switch: no igniter gets current unless the master is closed.

Join the controller's own hotspot and open the UI at **http://192.168.4.1** (or **http://fireworks.local**).

## Wi-Fi
- Access point only, on channel 1: **Fireworks-Ctrl**, WPA2 password **`20272027`**. Change `AP_PASS` in `src/main.cpp` if you want a different one. The controller never joins another Wi-Fi network.
- mDNS: `fireworks.local`

## ARM PIN
Arming requires the 4-digit PIN **`2027`** (`#define ARM_PIN` in `src/main.cpp`). Tap ARM and enter the PIN on the keypad; the controller arms as soon as the correct PIN is entered. The firmware rejects `/api/arm` unless `confirm=1` and `pin=2027`.

## Pins (active-LOW relays by default, `RELAY_ACTIVE_LOW` in `src/main.cpp`)
| Function | GPIO |
|---|---|
| CH1 | 16 |
| CH2 | 17 |
| CH3 | 18 |
| CH4 | 19 |
| CH5 | 21 |
| CH6 | 22 |
| CH7 | 23 |
| CH8 | 25 |
| MASTER | 26 |

GPIO 27 and GPIO 32 are unused and remain inputs.

Every output is driven to its OFF level as the first thing in `setup()`, before Wi-Fi starts.

## Safety logic (enforced in firmware)
- Boots DISARMED with all outputs off.
- A channel can only fire while the master is armed.
- Each fire is a timed pulse (default 1500 ms, configurable 200–5000 ms) that switches itself off. Each channel has its own timer, so multiple channels can fire simultaneously.
- Auto-disarm after 5 minutes with no activity, and immediately if the web page stops polling for 10 s while armed.
- DISARM turns off the master and every channel instantly.
- Re-firing a channel that already fired needs a second confirming tap (`confirm=1`).

## API
- `GET /api/state`: status; also counts as the heartbeat. `firing` is a list of the 1-based channel numbers currently on, and each channel's `on` reports its own state.
- `POST /api/pin?pin=XXXX`: checks the PIN for the keypad (does not arm)
- `POST /api/arm?confirm=1&pin=2027`
- `POST /api/disarm`
- `POST /api/fire?ch=N` (add `&confirm=1` to re-fire)
- `POST /api/reset`: clears the fired flags
- `POST /api/config?pulse=ms`

## Build / update
```
~/.platformio/penv/bin/pio run
~/.platformio/penv/bin/pio run -t upload            # USB
~/.platformio/penv/bin/pio run -t upload --upload-port fireworks.local   # ArduinoOTA
```
OTA needs the password in `secrets/ota_password.txt` (gitignored).
