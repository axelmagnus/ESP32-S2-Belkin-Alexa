/*
 * ESP32-S2 Belkin WeMo F7C027de -> Alexa (Matter) Bridge
 *
 * Exposes a local Belkin WeMo switch (F7C027de) to Amazon Alexa as a Matter
 * On/Off Plug-in Unit over local Wi-Fi, bypassing Belkin's retired cloud.
 *
 * Required Arduino-ESP32 Core: v3.1+ (tested with esp32:esp32 4.0.0)
 * REQUIRED Board Options on ESP32-S2 (to fit Matter in internal .dram0.bss):
 *   - Partition Scheme: "Matter 4MB with spiffs"
 *   - USB CDC On Boot:  "Disabled"
 *   - PSRAM:            "Disabled"
 *   - Upload Mode:      "Internal USB" (hold BOOT + tap RESET to upload)
 *
 * Because USB CDC is disabled to save DRAM, open http://<ESP32_IP>/ in any
 * browser on your LAN to view the Matter pairing code, QR URL, and controls.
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
WiFiServer webServer(80);

portMUX_TYPE gCommandMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool gPendingCommand = false;
volatile bool gTargetState = false;

uint32_t gIgnorePollUntilMs = 0;
uint32_t gLastPollMs = 0;
uint32_t gLastWifiRetryMs = 0;
bool gPendingDecommission = false;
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
  Serial.println("Serial commands (UART0):");
  Serial.println("  on / off / toggle | status | discover | pair | reset | help");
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

bool setBridgeState(bool turnOn) {
  gIgnorePollUntilMs = millis() + WEMO_POLL_COOLDOWN_MS;
  if (!applyStateToWemo(turnOn)) {
    return false;
  }
  OnOffPlugin.setOnOff(turnOn);
  setStatusLed(turnOn);
  return true;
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
  if (gPendingDecommission) {
    gPendingDecommission = false;
    delay(200);
    Matter.decommission();
  }
}

String htmlEscape(const String &in) {
  String out;
  out.reserve(in.length());
  for (size_t i = 0; i < in.length(); ++i) {
    char c = in[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

void handleWebClient() {
  WiFiClient client = webServer.accept();
  if (!client) {
    return;
  }

  String requestLine;
  const uint32_t deadline = millis() + 400;
  while (client.connected() && millis() < deadline) {
    if (client.available()) {
      requestLine = client.readStringUntil('\n');
      requestLine.trim();
      break;
    }
    delay(1);
  }
  while (client.available()) {
    client.read();
  }

  String actionNotice;
  bool redirectHome = false;
  if (requestLine.startsWith("GET /on ")) {
    actionNotice = setBridgeState(true) ? "Switched ON" : "Failed to switch ON";
    redirectHome = true;
  } else if (requestLine.startsWith("GET /off ")) {
    actionNotice = setBridgeState(false) ? "Switched OFF" : "Failed to switch OFF";
    redirectHome = true;
  } else if (requestLine.startsWith("GET /discover ")) {
    wemo.discover();
    redirectHome = true;
  } else if (requestLine.startsWith("GET /reset ")) {
    gPendingDecommission = true;
    actionNotice = "Decommissioning Matter fabric...";
  }

  if (redirectHome) {
    client.println("HTTP/1.1 303 See Other");
    client.println("Location: /");
    client.println("Connection: close");
    client.println();
    client.stop();
    return;
  }

  const bool commissioned = Matter.isDeviceCommissioned();
  const bool online = Matter.isOnline();
  const bool pluginOn = OnOffPlugin.getOnOff();
  const String pairingCode = Matter.isStackStarted() ? Matter.getManualPairingCode() : String("N/A");
  const String qrUrl = Matter.isStackStarted() ? Matter.getOnboardingQRCodeUrl() : String("");

  String html;
  html.reserve(1800);
  html += "<!DOCTYPE html><html><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'>"
          "<title>ESP32-S2 WeMo Alexa Bridge</title>"
          "<style>body{font-family:system-ui,sans-serif;max-width:560px;margin:24px auto;padding:0 16px;color:#111}"
          ".card{border:1px solid #ddd;border-radius:10px;padding:16px;margin:14px 0}"
          ".btn{display:inline-block;padding:10px 16px;border-radius:8px;text-decoration:none;color:#fff;background:#0b57d0;margin:4px 6px 4px 0}"
          ".btn.off{background:#555}.btn.warn{background:#b3261e}"
          "code{background:#f3f3f3;padding:2px 6px;border-radius:4px;font-size:1.05em}</style></head><body>"
          "<h2>ESP32-S2 Belkin F7C027de Bridge</h2>";

  if (actionNotice.length()) {
    html += "<p><b>" + htmlEscape(actionNotice) + "</b></p>";
  }

  html += "<div class='card'><h3>Alexa / Matter Status</h3>";
  html += "<p>Commissioned: <b>" + String(commissioned ? "Yes" : "No (ready to pair)") + "</b><br>";
  html += "Controller Session: <b>" + String(online ? "Connected" : "Waiting") + "</b></p>";
  if (!commissioned) {
    html += "<p>Manual Pairing Code: <code>" + htmlEscape(pairingCode) + "</code></p>";
    if (qrUrl.length()) {
      html += "<p><a href='" + htmlEscape(qrUrl) + "' target='_blank'>Open Matter QR Code</a></p>";
    }
    html += "<p><small>In Alexa App: Devices &rarr; + &rarr; Add Device &rarr; Matter &rarr; Enter code.</small></p>";
  }
  html += "</div>";

  html += "<div class='card'><h3>Belkin F7C027de Switch</h3>";
  if (wemo.hasEndpoint()) {
    html += "<p>Name: <b>" + htmlEscape(wemo.friendlyName().length() ? wemo.friendlyName() : "Belkin WeMo") + "</b><br>";
    html += "Endpoint: <code>" + wemo.ip().toString() + ":" + String(wemo.port()) + "</code><br>";
    html += "State: <b>" + String(pluginOn ? "ON" : "OFF") + "</b></p>";
  } else {
    html += "<p>Status: <b>Not discovered yet</b> (check 2.4 GHz Wi-Fi / SSDP)</p>";
  }
  html += "<p><a class='btn' href='/on'>Turn ON</a>"
          "<a class='btn off' href='/off'>Turn OFF</a>"
          "<a class='btn' href='/discover'>Re-Discover</a></p></div>";

  html += "<div class='card'><small>ESP32 IP: <code>" + WiFi.localIP().toString() + "</code></small><br><br>"
          "<a class='btn warn' href='/reset' onclick='return confirm(\"Reset Matter pairing?\")'>Reset Matter Pairing</a>"
          "</div></body></html>";

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html; charset=utf-8");
  client.println("Connection: close");
  client.println();
  client.print(html);
  client.stop();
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
    if (setBridgeState(nextState)) {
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
  Serial.println("\r\n=== ESP32-S2 Belkin F7C027de -> Alexa Matter Bridge ===");
  initStatusLed();
  bootButton.begin(kDecommissionButtonPin);

  if (std::strcmp(WIFI_SSID, "YOUR_WIFI_SSID") == 0) {
    Serial.println("[warn] WIFI_SSID is still set to the placeholder in config.h!");
  }

  WiFi.setHostname("esp32-wemo-bridge");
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

  webServer.begin();
  Serial.printf("[web] Dashboard ready at http://%s/\r\n", WiFi.localIP().toString().c_str());
  printPairingInfo();
  printHelp();
}

void loop() {
  matterRestartIfNoFabric();
  ensureWiFiConnected();
  handleWebClient();
  handleDecommissionButton();
  handleSerialConsole();
  processPendingMatterCommand();
  pollWemoStateIfDue();
  delay(20);
}
