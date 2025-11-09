#include <Arduino.h>
#include <HardwareSerial.h>
// BLE includes guarded to reduce IntelliSense include warnings
#if __has_include(<BLEDevice.h>)
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>
#else
class BLEAdvertising;
class BLEServerCallbacks;
class BLEServer {
 public:
  void setCallbacks(BLEServerCallbacks*);
  BLEAdvertising* getAdvertising();
};
class BLECharacteristic {
 public:
  void setValue(const uint8_t*, size_t);
  void notify();
};
class BLEHIDDevice {
 public:
  BLECharacteristic* inputReport(int);
  BLECharacteristic* outputReport(int);
  void manufacturer();
  void pnp(uint8_t, uint16_t, uint16_t, uint16_t);
  void hidInfo(uint8_t, uint8_t);
  void reportMap(uint8_t*, size_t);
  void startServices();
  auto hidService();
};
class BLESecurity {
 public:
  void setAuthenticationMode(int);
  void setCapability(int);
  void setInitEncryptionKey(int);
};
class BLEAdvertising {
 public:
  void setAppearance(int);
  void addServiceUUID(...);
  void start();
};
class BLEDevice {
 public:
  static void init(const char*);
  static BLEServer* createServer();
};
#ifndef ESP_LE_AUTH_BOND
#define ESP_LE_AUTH_BOND 1
#endif
#ifndef ESP_IO_CAP_NONE
#define ESP_IO_CAP_NONE 0
#endif
#ifndef ESP_BLE_ENC_KEY_MASK
#define ESP_BLE_ENC_KEY_MASK 1
#endif
#ifndef ESP_BLE_ID_KEY_MASK
#define ESP_BLE_ID_KEY_MASK 2
#endif
#ifndef HID_KEYBOARD
#define HID_KEYBOARD 0x3C
#endif
#endif
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>

// Configuration
static const char *AP_SSID = "rebt";        // open AP, no password
static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 15000;
static const byte DNS_PORT = 53;
static const uint16_t KEY_STROKE_DELAY_US = 1500; // press->release delay
static const uint16_t KEY_GAP_DELAY_US = 2000;    // gap between key presses

// Globals
Preferences prefs;
WebServer server(80);
DNSServer dnsServer;
IPAddress apIP(192, 168, 4, 1);
bool portalActive = false;
bool bleReady = false;
bool bleConnected = false;
bool httpStarted = false;

// BLE HID globals
BLEHIDDevice *hid = nullptr;
BLECharacteristic *inputKeyboard = nullptr; // notify to host
BLEServer *bleServer = nullptr;

// Keycode helpers
uint8_t keycodeForChar(char c, bool &needsShift);
void typeText(const String &text);
void startBLEKeyboard();

// Forward declarations
bool loadCredentials(String &ssid, String &password);
void saveCredentials(const String &ssid, const String &password);
bool connectToWiFi(const String &ssid, const String &password, uint32_t timeoutMs = WIFI_CONNECT_TIMEOUT_MS);
void startCaptivePortal();
void stopCaptivePortal();
void handleRoot();
void handleScanJson();
void handleSave();
void startHttpServer();
void handleInputPage();

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("[BOOT] Starting...");

  WiFi.mode(WIFI_STA);

  String ssid, password;
  if (loadCredentials(ssid, password) && ssid.length() > 0) {
    Serial.printf("[WIFI] Stored credentials found: SSID='%s'. Trying to connect...\n", ssid.c_str());
    if (connectToWiFi(ssid, password)) {
      Serial.printf("[WIFI] Connected. IP: %s\n", WiFi.localIP().toString().c_str());
      portalActive = false;
      startHttpServer();
      // Start BLE keyboard service after network is up
      startBLEKeyboard();
      bleReady = true;
      return;
    } else {
      Serial.println("[WIFI] Failed to connect with stored credentials.");
    }
  } else {
    Serial.println("[WIFI] No stored credentials.");
  }

  Serial.println("[AP] Starting captive portal...");
  startCaptivePortal();
}

void loop() {
  if (portalActive) {
    dnsServer.processNextRequest();
    server.handleClient();
  }
  // Even when not in portal, keep HTTP for typing API
  if (!portalActive) {
    server.handleClient();
  }
}

// Storage helpers
bool loadCredentials(String &ssid, String &password) {
  bool found = false;
  prefs.begin("wifi", true);
  ssid = prefs.getString("ssid", "");
  password = prefs.getString("password", "");
  prefs.end();
  if (ssid.length() > 0) {
    found = true;
  }
  return found;
}

void saveCredentials(const String &ssid, const String &password) {
  prefs.begin("wifi", false);
  prefs.putString("ssid", ssid);
  prefs.putString("password", password);
  prefs.end();
}

// WiFi connect helper
bool connectToWiFi(const String &ssid, const String &password, uint32_t timeoutMs) {
  Serial.printf("[WIFI] Connecting to '%s'...\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), password.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WIFI] Connected. IP: %s\n", WiFi.localIP().toString().c_str());
    return true;
  }
  Serial.println("[WIFI] Connection failed.");
  return false;
}

// Captive portal
void startCaptivePortal() {
  // AP mode (open network, DHCP on by default)
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA); // AP + scan capability
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID);
  delay(200);
  Serial.printf("[AP] '%s' up. IP: %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());

  // DNS server: resolve all domains to AP IP
  dnsServer.start(DNS_PORT, "*", apIP);

  // Ensure HTTP server and core routes are ready
  startHttpServer();


  // Common captive portal probes
  server.on("/generate_204", HTTP_GET, []() {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + String("/"), true);
    server.send(302, "text/plain", "");
  });
  server.on("/hotspot-detect.html", HTTP_GET, []() {
    handleRoot();
  });

  server.onNotFound([]() {
    // Always redirect unknown paths to the portal root
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + String("/"), true);
    server.send(302, "text/plain", "");
  });

  portalActive = true;
}

void stopCaptivePortal() {
  // Stop DNS and AP, keep STA
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  portalActive = false;
  Serial.println("[AP] Captive portal stopped.");
}

void handleRoot() {
  static const char PAGE[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8" />
  <title>rebt setup</title>
  <meta name="viewport" content="width=device-width,initial-scale=1" />
  <style>
    body{font-family:sans-serif;margin:20px;}
    .ssid{padding:8px;border:1px solid #ddd;margin:6px 0;border-radius:6px;cursor:pointer;}
    .ssid:hover{background:#f4f4f4}
    #networks{margin:10px 0;}
    label{display:block;margin:10px 0 4px}
    input,button{padding:8px;font-size:16px}
    button{margin-top:12px}
  </style>
  </head>
<body>
  <h2>rebt Wi‑Fi setup</h2>
  <p><a href="/input">Open Keyboard Input Page</a></p>
  <p>Select a network or enter SSID manually.</p>
  <div id="networks">Scanning...</div>
  <form method="POST" action="/save">
    <label>SSID</label>
    <input name="ssid" id="ssid" placeholder="Network name" required>
    <label>Password</label>
    <input name="password" id="password" placeholder="Password" type="password">
    <button type="submit">Save & Connect</button>
  </form>
  <script>
    function render(list){
      const container=document.getElementById('networks');
      container.innerHTML='';
      list.forEach(n=>{
        const div=document.createElement('div');
        div.className='ssid';
        div.textContent=`${n.ssid} (${n.rssi} dBm) ${n.enc?'🔒':''}`;
        div.onclick=()=>{document.getElementById('ssid').value=n.ssid;};
        container.appendChild(div);
      });
      if(list.length===0){container.textContent='No networks found. Try rescanning.'}
    }
    async function scan(){
      try{
        const res=await fetch('/scan.json');
        const json=await res.json();
        render(json);
      }catch(e){
        document.getElementById('networks').textContent='Scan failed';
      }
    }
    scan();
  </script>
</body>
</html>
)HTML";
  server.send(200, "text/html", PAGE);
}

void handleScanJson() {
  // Perform synchronous scan
  int n = WiFi.scanNetworks();
  String json = "[";
  for (int i = 0; i < n; ++i) {
    if (i) json += ",";
    json += "{\"ssid\":\"" + WiFi.SSID(i) + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
    json += "\"enc\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  json += "]";
  server.send(200, "application/json", json);
}

void handleSave() {
  if (!server.hasArg("ssid")) {
    server.send(400, "text/plain", "Missing 'ssid'.");
    return;
  }
  String ssid = server.arg("ssid");
  String password = server.arg("password");

  saveCredentials(ssid, password);
  server.send(200, "text/html", "<html><body><p>Credentials saved. Trying to connect...</p><p>If successful, the AP will close.</p></body></html>");

  // Attempt to connect immediately
  bool ok = connectToWiFi(ssid, password, WIFI_CONNECT_TIMEOUT_MS);
  if (ok) {
    stopCaptivePortal();
    Serial.println("[WIFI] Connected via portal.");
    startHttpServer();
    startBLEKeyboard();
    bleReady = true;
  } else {
    Serial.println("[WIFI] Connection failed. Staying in AP mode.");
  }
}

void startHttpServer() {
  if (httpStarted) return;
  server.on("/", HTTP_GET, handleRoot);
  server.on("/scan.json", HTTP_GET, handleScanJson);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/input", HTTP_GET, handleInputPage);
  server.on("/type", HTTP_POST, []() {
    if (!server.hasArg("text")) {
      server.send(400, "text/plain", "Missing 'text'.");
      return;
    }
    String text = server.arg("text");
    if (!bleReady || !bleConnected) {
      server.send(503, "text/plain", "BLE keyboard not connected.");
      return;
    }
    typeText(text);
    server.send(200, "text/plain", "OK");
  });
  server.begin();
  httpStarted = true;
  Serial.println("[HTTP] Server listening on port 80.");
}

void handleInputPage() {
  static const char PAGE[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8" />
  <title>rebt keyboard input</title>
  <meta name="viewport" content="width=device-width,initial-scale=1" />
  <style>
    body{font-family:sans-serif;margin:20px;}
    textarea{width:100%;height:160px;padding:10px;font-size:16px}
    button{padding:10px 14px;font-size:16px;margin-top:10px}
    .status{margin-top:10px;color:#555}
  </style>
</head>
<body>
  <h2>Keyboard Input</h2>
  <p>Type text below and click Send. Ensure your BLE host is paired and connected to <strong>rebt-kb</strong>.</p>
  <textarea id="txt" placeholder="Type here..."></textarea>
  <div>
    <button onclick="send()">Send</button>
  </div>
  <div class="status" id="status"></div>
  <script>
    async function send(){
      const v = document.getElementById('txt').value;
      const body = 'text=' + encodeURIComponent(v);
      try{
        const res = await fetch('/type', { method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body });
        if(res.ok){
          document.getElementById('status').textContent = 'Sent OK';
        } else if (res.status === 503){
          document.getElementById('status').textContent = 'BLE keyboard not connected';
        } else {
          document.getElementById('status').textContent = 'Error: ' + res.status;
        }
      }catch(e){
        document.getElementById('status').textContent = 'Network error';
      }
    }
  </script>
</body>
</html>
)HTML";
  server.send(200, "text/html", PAGE);
}

// ===== BLE Keyboard Implementation =====
class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer) override {
    bleConnected = true;
    Serial.println("[BLE] Client connected.");
  }
  void onDisconnect(BLEServer *pServer) override {
    bleConnected = false;
    Serial.println("[BLE] Client disconnected.");
    // Keep advertising for reconnection
    pServer->getAdvertising()->start();
  }
};

void startBLEKeyboard() {
  if (bleReady) return;

  BLEDevice::init("rebt-kb");
  bleServer = BLEDevice::createServer();
  bleServer->setCallbacks(new ServerCallbacks());

  // Security and bonding so the connection is persistent across power cycles
  BLESecurity *pSecurity = new BLESecurity();
  pSecurity->setAuthenticationMode(ESP_LE_AUTH_BOND);
  pSecurity->setCapability(ESP_IO_CAP_NONE);
  pSecurity->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);

  hid = new BLEHIDDevice(bleServer);
  inputKeyboard = hid->inputReport(1);   // report ID
  BLECharacteristic *outputKeyboard = hid->outputReport(1);

  hid->manufacturer()->setValue("rebt");
  hid->pnp(0x02, 0xE502, 0xA111, 0x0210);
  hid->hidInfo(0x00, 0x01);

  // HID Report Descriptor for a simple keyboard
  static const uint8_t reportMap[] = {
      0x05, 0x01,        // Usage Page (Generic Desktop)
      0x09, 0x06,        // Usage (Keyboard)
      0xA1, 0x01,        // Collection (Application)
      0x85, 0x01,        //   Report ID (1)
      0x05, 0x07,        //   Usage Page (Key Codes)
      0x19, 0xE0,        //   Usage Minimum (224)
      0x29, 0xE7,        //   Usage Maximum (231)
      0x15, 0x00,        //   Logical Minimum (0)
      0x25, 0x01,        //   Logical Maximum (1)
      0x75, 0x01,        //   Report Size (1)
      0x95, 0x08,        //   Report Count (8) - modifiers
      0x81, 0x02,        //   Input (Data, Variable, Absolute)
      0x75, 0x08,        //   Report Size (8)
      0x95, 0x01,        //   Report Count (1) - reserved
      0x81, 0x01,        //   Input (Constant)
      0x75, 0x08,        //   Report Size (8)
      0x95, 0x06,        //   Report Count (6) - keycodes
      0x15, 0x00,
      0x25, 0x65,
      0x05, 0x07,
      0x19, 0x00,
      0x29, 0x65,
      0x81, 0x00,        //   Input (Data, Array)
      0x05, 0x08,
      0x19, 0x01,
      0x29, 0x03,
      0x75, 0x01,
      0x95, 0x03,
      0x91, 0x02,        //   Output (Data, Variable, Absolute) - LEDs
      0x75, 0x05,
      0x95, 0x01,
      0x91, 0x01,        //   Output (Constant)
      0xC0               // End Collection
  };
  hid->reportMap((uint8_t *)reportMap, sizeof(reportMap));
  hid->startServices();
  BLEAdvertising *advertising = bleServer->getAdvertising();
  advertising->setAppearance(HID_KEYBOARD);
  advertising->addServiceUUID(hid->hidService()->getUUID());
  advertising->start();
  Serial.println("[BLE] HID keyboard advertising as 'rebt-kb'.");
}

uint8_t keycodeForChar(char c, bool &needsShift) {
  needsShift = false;
  if (c >= 'a' && c <= 'z') {
    return 0x04 + (c - 'a'); // 'a' -> 0x04
  }
  if (c >= 'A' && c <= 'Z') {
    needsShift = true;
    return 0x04 + (c - 'A');
  }
  if (c >= '1' && c <= '9') {
    return 0x1E + (c - '1'); // '1' -> 0x1E
  }
  if (c == '0') return 0x27;
  if (c == ' ') return 0x2C;
  if (c == '\n' || c == '\r') return 0x28; // Enter
  if (c == '-') return 0x2D;
  if (c == '=') return 0x2E;
  if (c == '[') return 0x2F;
  if (c == ']') return 0x30;
  if (c == ';') return 0x33;
  if (c == '\'') return 0x34;
  if (c == '`') return 0x35;
  if (c == ',') return 0x36;
  if (c == '.') return 0x37;
  if (c == '/') return 0x38;
  if (c == '\\') return 0x31;
  if (c == '\t') return 0x2B;
  // Fallback: not supported
  return 0x00;
}

void pressKey(uint8_t keycode, bool shift) {
  uint8_t report[8] = {0};
  if (shift) report[0] = 0x02; // Left Shift
  report[2] = keycode;
  inputKeyboard->setValue(report, sizeof(report));
  inputKeyboard->notify();
}

void releaseKeys() {
  uint8_t report[8] = {0};
  inputKeyboard->setValue(report, sizeof(report));
  inputKeyboard->notify();
}

void typeText(const String &text) {
  if (!bleConnected) return;
  for (size_t i = 0; i < text.length(); ++i) {
    bool shift = false;
    uint8_t code = keycodeForChar(text[i], shift);
    if (code != 0x00) {
      pressKey(code, shift);
      delayMicroseconds(KEY_STROKE_DELAY_US);
      releaseKeys();
      delayMicroseconds(KEY_GAP_DELAY_US);
    }
  }
}