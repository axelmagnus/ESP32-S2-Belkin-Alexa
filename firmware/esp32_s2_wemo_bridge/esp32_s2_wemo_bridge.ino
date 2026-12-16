/*
 * ESP32-S2 Belkin WeMo F7C027de -> Alexa (Matter) Bridge
 *
 * Exposes a local Belkin WeMo switch (F7C027de) to Amazon Alexa as a Matter
 * On/Off Plug-in Unit over local Wi-Fi, bypassing Belkin's retired cloud.
 *
 * Required Arduino-ESP32 Core: v3.1+ (tested with esp32:esp32 4.0.0)
 * Recommended Board Options:
 *   - Partition Scheme: "Matter 4MB with spiffs" (or "Huge APP (3MB No OTA/1MB SPIFFS)")
 *   - USB CDC On Boot:  "Enabled"
 */

#include <Arduino.h>
#include <Matter.h>
#include <WiFi.h>
#include <cstring>

#include "config.h"
#include "wemo_client.h"

#ifdef BOOT_PIN
constexpr uint8_t kDecommissionButtonPin = BOOT_PIN;
#else
constexpr uint8_t kDecommissionButtonPin = 0;
#endif

MatterOnOffPlugin OnOffPlugin;
MatterButton bootButton;
WemoClient wemo;

portMUX_TYPE gCommandMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool gPendingCommand = false;
volatile bool gTargetState = false;

uint32_t gIgnorePollUntilMs = 0;
uint32_t gLastPollMs = 0;
uint32_t gLastWifiRetryMs = 0;
String gSerialBuffer;

void setStatusLed(bool on) {
#ifdef LED_BUILTIN
  digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
#else
  (void)on;
#endif
}

void initStatusLed() {
#ifdef NEOPIXEL_POWER
  pinMode(NEOPIXEL_POWER, OUTPUT);
  digitalWrite(NEOPIXEL_POWER, NEOPIXEL_POWER_ON);
#endif
#ifdef LED_BUILTIN
  pinMode(LED_BUILTIN, OUTPUT);
  setStatusLed(false);
#endif
}

void printPairingInfo() {
  if (!Matter.isStackStarted()) {
    Serial.println("[matter] Stack not started.");
    return;
  }
  if (Matter.isDeviceCommissioned()) {
    Serial.println("[matter] Device is already commissioned to a fabric.");
    return;
  }
  Serial.println("--------------------------------------------------");
  Serial.println("Matter On-Network Pairing (Alexa App -> + -> Matter):");
  Serial.printf("  Manual Pairing Code: %s\r\n", Matter.getManualPairingCode().c_str());
  Serial.printf("  QR Code URL:         %s\r\n", Matter.getOnboardingQRCodeUrl().c_str());
  Serial.println("--------------------------------------------------");
}

void printHelp() {
  Serial.println("Serial commands:");
  Serial.println("  on       - Turn Belkin F7C027de ON and sync Alexa");
  Serial.println("  off      - Turn Belkin F7C027de OFF and sync Alexa");
  Serial.println("  toggle   - Toggle Belkin F7C027de state");
  Serial.println("  status   - Print Wi-Fi, Matter, and WeMo status");
  Serial.println("  discover - Re-run SSDP discovery for Belkin WeMo");
  Serial.println("  pair     - Print Matter pairing code & QR URL");
  Serial.println("  reset    - Decommission Matter fabric (factory reset)");
  Serial.println("  help     - Show this help");
}

bool applyStateToWemo(bool turnOn) {
  if (wemo.setBinaryState(turnOn)) {
    return true;
  }
  // If cached IP/port went stale (e.g. switch rebooted or DHCP renewed), re-discover once.
  Serial.println("[bridge] Command failed; re-discovering WeMo switch and retrying...");
  if (wemo.discover() && wemo.setBinaryState(turnOn)) {
    return true;
  }
  Serial.println("[bridge] Failed to reach Belkin F7C027de.");
  return false;
}

// Executed inside the Matter task context — keep non-blocking!
bool onMatterStateChange(bool state) {
  Serial.printf("[matter] Alexa/Matter requested state: %s\r\n", state ? "ON" : "OFF");
  portENTER_CRITICAL(&gCommandMux);
  gTargetState = state;
  gPendingCommand = true;
  portEXIT_CRITICAL(&gCommandMux);
  gIgnorePollUntilMs = millis() + WEMO_POLL_COOLDOWN_MS;
  setStatusLed(state);
  return true;
}

void ensureWiFiConnected() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  const uint32_t now = millis();
  if (now - gLastWifiRetryMs >= 10000UL) {
    gLastWifiRetryMs = now;
    Serial.println("[wifi] Connection lost; reconnecting...");
    WiFi.reconnect();
  }
}

void processPendingMatterCommand() {
  bool hasCmd = false;
  bool desired = false;

  portENTER_CRITICAL(&gCommandMux);
  if (gPendingCommand) {
    hasCmd = true;
    desired = gTargetState;
    gPendingCommand = false;
  }
  portEXIT_CRITICAL(&gCommandMux);

  if (!hasCmd) {
    return;
  }

  if (applyStateToWemo(desired)) {
    Serial.printf("[bridge] Belkin F7C027de switched %s\r\n", desired ? "ON" : "OFF");
    setStatusLed(desired);
  }
}

void pollWemoStateIfDue() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }
  const uint32_t now = millis();
  if (static_cast<int32_t>(now - gIgnorePollUntilMs) < 0) {
    return;
  }
  if (now - gLastPollMs < WEMO_POLL_INTERVAL_MS) {
    return;
  }
  gLastPollMs = now;

  bool actualState = false;
  if (!wemo.getBinaryState(actualState)) {
    return;
  }

  if (actualState != OnOffPlugin.getOnOff()) {
    Serial.printf("[bridge] WeMo physical state changed -> %s (syncing Matter)\r\n",
                  actualState ? "ON" : "OFF");
    OnOffPlugin.setOnOff(actualState);
    setStatusLed(actualState);
  }
}

void handleDecommissionButton() {
  matterButtonEvent_t ev;
  while ((ev = bootButton.poll()) != MATTER_BUTTON_NONE) {
    if (ev == MATTER_BUTTON_LONG_HOLD) {
      Serial.println("[matter] BOOT button held 5s — decommissioning Matter fabric...");
      Matter.decommission();
    }
  }
}

void executeSerialCommand(const String &rawCmd) {
  String cmd = rawCmd;
  cmd.trim();
  cmd.toLowerCase();
  if (cmd.length() == 0) {
    return;
  }

  if (cmd == "on" || cmd == "off" || cmd == "toggle") {
    bool nextState = (cmd == "on") ? true : (cmd == "off") ? false : !OnOffPlugin.getOnOff();
    gIgnorePollUntilMs = millis() + WEMO_POLL_COOLDOWN_MS;
    if (applyStateToWemo(nextState)) {
      OnOffPlugin.setOnOff(nextState);
      setStatusLed(nextState);
      Serial.printf("[serial] Switch set to %s\r\n", nextState ? "ON" : "OFF");
    }
  } else if (cmd == "discover") {
    wemo.discover();
  } else if (cmd == "pair") {
    printPairingInfo();
  } else if (cmd == "status") {
    Serial.printf("[status] Wi-Fi: %s (%s)\r\n",
                  WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected",
                  WiFi.localIP().toString().c_str());
    Serial.printf("[status] Matter: commissioned=%s online=%s plugin=%s\r\n",
                  Matter.isDeviceCommissioned() ? "Y" : "N",
                  Matter.isOnline() ? "Y" : "N",
                  OnOffPlugin.getOnOff() ? "ON" : "OFF");
    if (wemo.hasEndpoint()) {
      bool actual = false;
      bool ok = wemo.getBinaryState(actual);
      Serial.printf("[status] WeMo: %s:%u ('%s') reachable=%s state=%s\r\n",
                    wemo.ip().toString().c_str(), wemo.port(),
                    wemo.friendlyName().c_str(),
                    ok ? "Y" : "N", ok ? (actual ? "ON" : "OFF") : "unknown");
    } else {
      Serial.println("[status] WeMo: not yet discovered");
    }
  } else if (cmd == "reset") {
    Serial.println("[matter] Decommissioning Matter fabric...");
    Matter.decommission();
  } else if (cmd == "help") {
    printHelp();
  } else {
    Serial.printf("Unknown command '%s'. Type 'help'.\r\n", cmd.c_str());
  }
}

void handleSerialConsole() {
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    if (c == '\r' || c == '\n') {
      if (gSerialBuffer.length() > 0) {
        executeSerialCommand(gSerialBuffer);
        gSerialBuffer = "";
      }
    } else if (gSerialBuffer.length() < 64) {
      gSerialBuffer += c;
    }
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  // Brief wait so native USB CDC consoles catch boot logs without blocking headless use.
  const uint32_t serialWaitStart = millis();
  while (!Serial && (millis() - serialWaitStart < 1500)) {
    delay(10);
  }

  Serial.println("\r\n=== ESP32-S2 Belkin F7C027de -> Alexa Matter Bridge ===");
  initStatusLed();
  bootButton.begin(kDecommissionButtonPin);

  if (std::strcmp(WIFI_SSID, "YOUR_WIFI_SSID") == 0) {
    Serial.println("[warn] WIFI_SSID is still set to the placeholder in config.h!");
  }

#if !CONFIG_ENABLE_CHIPOBLE
  matterConnectWiFi(WIFI_SSID, WIFI_PASSWORD);
#else
  WiFi.mode(WIFI_STA);
  WiFi.enableIPv6(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
#endif

  wemo.configure(WEMO_IP, WEMO_PORT, WEMO_FRIENDLY_NAME);

  bool initialState = false;
  if (wemo.discover()) {
    wemo.getBinaryState(initialState);
  } else {
    Serial.println("[wemo] Switch not found during boot; will retry on demand/poll.");
  }

  OnOffPlugin.begin(initialState);
  OnOffPlugin.onChange(onMatterStateChange);
  setStatusLed(initialState);

  Matter.setVendorName(MATTER_VENDOR_NAME);
  Matter.setProductName(MATTER_PRODUCT_NAME);
  Matter.setDeviceName(MATTER_DEVICE_NAME);
  Matter.begin();

  matterWaitUntilReady();
  OnOffPlugin.updateAccessory();
  printHelp();
}

void loop() {
  matterRestartIfNoFabric();
  ensureWiFiConnected();
  handleDecommissionButton();
  handleSerialConsole();
  processPendingMatterCommand();
  pollWemoStateIfDue();
  delay(20);
}
