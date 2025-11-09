# rebt ESP32‑C3 Wi‑Fi + BLE Keyboard

An ESP32‑C3 project that:
- Manages Wi‑Fi with persistent credentials stored in NVS (`Preferences`).
- Falls back to an open AP named `rebt` with DHCP and a captive portal for setup.
- Provides a simple web UI to scan networks, save credentials, and type text.
- Exposes an HTTP endpoint that types received text on a connected BLE host.
- Acts as a BLE HID keyboard (`rebt-kb`) with bonding so pairing persists across power cycles.

## Features
- Wi‑Fi auto‑connect from stored credentials (NVS)
- Captive portal on failure with SSID `rebt` (no password)
- DNS redirection to portal root
- Network scan and credential save via web page
- BLE HID keyboard advertising as `rebt-kb`
- Persistent BLE pairing (bonding)
- HTTP typing endpoint (`/type`) and browser input page (`/input`)

## Hardware
- Board: `ESP32‑C3‑DevKitM‑1` (default). Other ESP32/C3 boards should work with minor config changes.
- Power: USB or suitable 5V source

## Project Structure
```
rebt/
├─ platformio.ini
├─ src/
│  └─ main.cpp        # Wi‑Fi manager, captive portal, BLE keyboard, HTTP server
└─ .vscode/           # Auto‑generated PlatformIO IntelliSense config
```

## Build and Upload
### Using VSCode + PlatformIO
1. Install the PlatformIO IDE extension.
2. Open the project folder.
3. Select environment `esp32-c3-devkitm-1`.
4. Run: Build → Upload → Monitor.

### Using CLI
```bash
python3 -m pip install -U platformio
python3 -m platformio run -e esp32-c3-devkitm-1
python3 -m platformio run -e esp32-c3-devkitm-1 -t upload
python3 -m platformio device monitor -b 115200
```

## Configuration
- `platformio.ini` sets the board and framework:
  - `board = esp32-c3-devkitm-1`
  - `framework = arduino`
  - `board_build.partitions = no_ota.csv` (larger app partition to fit BLE + portal)
- Key constants in `src/main.cpp`:
  - `AP_SSID` → default AP SSID `rebt`
  - `WIFI_CONNECT_TIMEOUT_MS` → station connect timeout
  - `KEY_STROKE_DELAY_US`, `KEY_GAP_DELAY_US` → microsecond delays for typing cadence

To set an AP password, change:
```cpp
WiFi.softAP(AP_SSID /*, "your-password"*/);
```

## First‑Run Behavior
1. On boot, the device tries to connect using saved credentials.
2. If no credentials or connection fails, it starts AP mode:
   - SSID: `rebt` (open)
   - IP: `192.168.4.1`
   - Captive portal redirects most URLs to the setup page.

## Web UI and API
### Setup Portal (root)
- Path: `/`
- Allows scanning nearby networks and entering SSID/password.
- Submits to `/save` to persist credentials and attempt connection immediately.

### Input Page
- Path: `/input`
- Text area + Send button that POSTs to `/type`.
- Shows status messages (OK, not connected, error code).

### Endpoints
- `GET /` → Setup portal HTML
- `GET /scan.json` → JSON list of nearby networks
- `POST /save` → Save Wi‑Fi credentials; attempts connection
- `GET /input` → Keyboard input page
- `POST /type` → Type text on BLE host

#### `/type` request example
```bash
curl -X POST -d "text=Hello from rebt" http://<device-ip>/type
```
- Content‑Type: `application/x-www-form-urlencoded`
- Returns `200 OK` if sent; `503` if BLE keyboard not connected.

AP mode URL: `http://192.168.4.1/type`  
STA mode URL: `http://<device-ip>/type` (shown in serial logs)

## BLE Keyboard
- Device name: `rebt-kb`
- HID: Keyboard report descriptor
- Bonding enabled for persistent pairing
- After pairing once, most hosts auto‑reconnect on subsequent boots.

### Typing cadence
- Defaults: `KEY_STROKE_DELAY_US = 1500`, `KEY_GAP_DELAY_US = 2000`
- If your host misses characters, increase both (e.g., 2500 / 3500). If too slow, decrease.

## Troubleshooting
- Program too large: If you see a flash size error, ensure `board_build.partitions = no_ota.csv` is present in `platformio.ini`.
- Captive portal doesn’t redirect: Open `http://192.168.4.1/` directly.
- BLE keyboard not typing: Confirm host is connected to `rebt-kb`. The `/type` endpoint returns `503` if not connected.
- VSCode includes warning: Use “PlatformIO: Rebuild C/C++ Project Index” and “C/C++: Reset IntelliSense Database”.
- Clear Wi‑Fi credentials: Add a temporary route in code to call `Preferences` with `prefs.begin("wifi", false); prefs.clear(); prefs.end();` then reboot.

## Security Notes
- AP `rebt` is intentionally open (no password) for provisioning simplicity. You can add a password in `softAP()` if needed.
- The `/type` endpoint is unauthenticated. If the device is on a shared network, consider adding a token check or restricting access.

## License
No license specified by the author. If you plan to publish or reuse, please add an appropriate license file.