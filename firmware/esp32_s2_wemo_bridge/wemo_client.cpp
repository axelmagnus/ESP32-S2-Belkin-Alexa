#include "wemo_client.h"
#include "config.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiUdp.h>

namespace {
constexpr const char *kSsdpMulticastIp = "239.255.255.250";
constexpr uint16_t kSsdpPort = 1900;
constexpr const char *kBelkinSwitchSt = "urn:Belkin:device:controllee:1";
constexpr const char *kSoapService = "urn:Belkin:service:basicevent:1";
constexpr const char *kSoapControlPath = "/upnp/control/basicevent1";
constexpr uint16_t kCandidatePorts[] = {49153, 49154, 49152, 49155, 49151};
}  // namespace

void WemoClient::configure(const char *staticIp, uint16_t portHint, const char *friendlyNameFilter) {
  _staticIp = staticIp ? String(staticIp) : String();
  _staticIp.trim();
  _portHint = portHint;
  _friendlyNameFilter = friendlyNameFilter ? String(friendlyNameFilter) : String();
  _friendlyNameFilter.trim();
  invalidate();
}

void WemoClient::invalidate() {
  _resolved = false;
  _friendlyName = "";
}

bool WemoClient::ensureEndpoint() {
  if (_resolved) {
    return true;
  }
  return discover();
}

bool WemoClient::discover() {
  invalidate();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[wemo] Cannot discover: Wi-Fi is not connected.");
    return false;
  }
  if (_staticIp.length() > 0) {
    return probeStaticIp();
  }
  return discoverViaSsdp();
}

bool WemoClient::probeStaticIp() {
  IPAddress targetIp;
  if (!targetIp.fromString(_staticIp)) {
    Serial.printf("[wemo] Invalid static WEMO_IP: %s\r\n", _staticIp.c_str());
    return false;
  }

  auto tryPort = [&](uint16_t port) -> bool {
    _ip = targetIp;
    _port = port;
    _resolved = true;
    bool dummyState = false;
    if (getBinaryState(dummyState)) {
      String name;
      if (fetchSetupFriendlyName(targetIp, port, "/setup.xml", name)) {
        _friendlyName = name;
      }
      Serial.printf("[wemo] Static switch verified at %s:%u (%s)\r\n",
                    _ip.toString().c_str(), _port,
                    _friendlyName.length() ? _friendlyName.c_str() : "Belkin WeMo");
      return true;
    }
    _resolved = false;
    return false;
  };

  if (_portHint != 0 && tryPort(_portHint)) {
    return true;
  }

  for (uint16_t port : kCandidatePorts) {
    if (port == _portHint) {
      continue;
    }
    if (tryPort(port)) {
      return true;
    }
  }

  Serial.printf("[wemo] Static probe failed for %s on ports 49151-49155\r\n", _staticIp.c_str());
  return false;
}

bool WemoClient::discoverViaSsdp() {
  WiFiUDP udp;
  if (!udp.begin(0)) {
    Serial.println("[wemo] Failed to open UDP socket for SSDP.");
    return false;
  }

  const String msearch = String("M-SEARCH * HTTP/1.1\r\n") +
                         "HOST: 239.255.255.250:1900\r\n" +
                         "MAN: \"ssdp:discover\"\r\n" +
                         "MX: 2\r\n" +
                         "ST: " + kBelkinSwitchSt + "\r\n\r\n";

  IPAddress multicastAddr;
  multicastAddr.fromString(kSsdpMulticastIp);

  // Send twice because UDP multicast can occasionally drop a single packet on Wi-Fi.
  for (int attempt = 0; attempt < 2; ++attempt) {
    udp.beginPacket(multicastAddr, kSsdpPort);
    udp.write(reinterpret_cast<const uint8_t *>(msearch.c_str()), msearch.length());
    udp.endPacket();
    delay(60);
  }

  Serial.println("[wemo] Listening for Belkin F7C027de SSDP replies...");
  const uint32_t deadline = millis() + 2600;
  char rxBuf[1024];

  while (static_cast<int32_t>(deadline - millis()) > 0) {
    int packetLen = udp.parsePacket();
    if (packetLen <= 0) {
      delay(25);
      continue;
    }

    int readLen = udp.read(rxBuf, sizeof(rxBuf) - 1);
    if (readLen <= 0) {
      continue;
    }
    rxBuf[readLen] = '\0';
    String packet(rxBuf);

    IPAddress foundIp;
    uint16_t foundPort = 0;
    String setupPath;
    if (!parseLocationHeader(packet, foundIp, foundPort, setupPath)) {
      continue;
    }

    String foundName;
    fetchSetupFriendlyName(foundIp, foundPort, setupPath, foundName);

    if (_friendlyNameFilter.length() > 0) {
      if (!foundName.equalsIgnoreCase(_friendlyNameFilter)) {
        Serial.printf("[wemo] Skipping '%s' at %s:%u (waiting for '%s')\r\n",
                      foundName.c_str(), foundIp.toString().c_str(), foundPort,
                      _friendlyNameFilter.c_str());
        continue;
      }
    }

    _ip = foundIp;
    _port = foundPort;
    _friendlyName = foundName;
    _resolved = true;
    udp.stop();

    Serial.printf("[wemo] Discovered '%s' at %s:%u\r\n",
                  _friendlyName.length() ? _friendlyName.c_str() : "Belkin WeMo",
                  _ip.toString().c_str(), _port);
    return true;
  }

  udp.stop();
  Serial.println("[wemo] No matching Belkin WeMo switch answered SSDP.");
  return false;
}

bool WemoClient::parseLocationHeader(const String &packet, IPAddress &outIp, uint16_t &outPort, String &outPath) {
  int lineStart = 0;
  while (lineStart < static_cast<int>(packet.length())) {
    int lineEnd = packet.indexOf('\n', lineStart);
    if (lineEnd < 0) {
      lineEnd = packet.length();
    }
    String line = packet.substring(lineStart, lineEnd);
    line.trim();
    lineStart = lineEnd + 1;

    String lowerLine = line;
    lowerLine.toLowerCase();
    if (!lowerLine.startsWith("location:")) {
      continue;
    }

    String url = line.substring(9);
    url.trim();
    if (!url.startsWith("http://")) {
      return false;
    }

    String rest = url.substring(7);
    int slashIdx = rest.indexOf('/');
    String hostPort = (slashIdx >= 0) ? rest.substring(0, slashIdx) : rest;
    outPath = (slashIdx >= 0) ? rest.substring(slashIdx) : "/setup.xml";

    int colonIdx = hostPort.indexOf(':');
    if (colonIdx < 0) {
      return false;
    }
    String ipStr = hostPort.substring(0, colonIdx);
    long portVal = hostPort.substring(colonIdx + 1).toInt();
    if (portVal <= 0 || portVal > 65535) {
      return false;
    }
    if (!outIp.fromString(ipStr)) {
      return false;
    }
    outPort = static_cast<uint16_t>(portVal);
    return true;
  }
  return false;
}

bool WemoClient::fetchSetupFriendlyName(const IPAddress &ip, uint16_t port, const String &path, String &outName) {
  WiFiClient client;
  HTTPClient http;
  const String url = String("http://") + ip.toString() + ":" + String(port) + path;

  http.setTimeout(WEMO_HTTP_TIMEOUT_MS);
  if (!http.begin(client, url)) {
    return false;
  }

  int code = http.GET();
  bool ok = false;
  if (code == HTTP_CODE_OK) {
    String payload = http.getString();
    ok = extractXmlTag(payload, "friendlyName", outName);
  }
  http.end();
  return ok;
}

bool WemoClient::getBinaryState(bool &isOn) {
  if (!ensureEndpoint()) {
    return false;
  }

  const String body =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
      "<s:Body>"
      "<u:GetBinaryState xmlns:u=\"urn:Belkin:service:basicevent:1\"></u:GetBinaryState>"
      "</s:Body>"
      "</s:Envelope>";

  String response;
  if (!sendSoapAction("GetBinaryState", body, response)) {
    return false;
  }

  String stateStr;
  if (!extractXmlTag(response, "BinaryState", stateStr)) {
    Serial.println("[wemo] GetBinaryState response missing <BinaryState> tag.");
    return false;
  }

  // Insight models may return "1|...|..." or "8|...", standard F7C027de returns "0" or "1".
  isOn = (stateStr.toInt() != 0);
  return true;
}

bool WemoClient::setBinaryState(bool turnOn) {
  if (!ensureEndpoint()) {
    return false;
  }

  const String body =
      String("<?xml version=\"1.0\" encoding=\"utf-8\"?>") +
      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
      "<s:Body>"
      "<u:SetBinaryState xmlns:u=\"urn:Belkin:service:basicevent:1\">"
      "<BinaryState>" + (turnOn ? "1" : "0") + "</BinaryState>"
      "</u:SetBinaryState>"
      "</s:Body>"
      "</s:Envelope>";

  String response;
  if (!sendSoapAction("SetBinaryState", body, response)) {
    return false;
  }

  String stateStr;
  if (extractXmlTag(response, "BinaryState", stateStr)) {
    if (stateStr.equalsIgnoreCase("Error")) {
      Serial.println("[wemo] Switch returned BinaryState=Error.");
      return false;
    }
  }
  return true;
}

bool WemoClient::sendSoapAction(const char *action, const String &bodyXml, String &responseOut) {
  if (WiFi.status() != WL_CONNECTED || !_resolved) {
    return false;
  }

  WiFiClient client;
  HTTPClient http;
  const String url = String("http://") + _ip.toString() + ":" + String(_port) + kSoapControlPath;

  http.setTimeout(WEMO_HTTP_TIMEOUT_MS);
  if (!http.begin(client, url)) {
    invalidate();
    return false;
  }

  http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
  http.addHeader("SOAPACTION", String("\"") + kSoapService + "#" + action + "\"");

  int httpCode = http.POST(bodyXml);
  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("[wemo] %s HTTP error %d from %s:%u\r\n",
                  action, httpCode, _ip.toString().c_str(), _port);
    http.end();
    // Connection-level failures or unexpected ports trigger re-discovery next time.
    if (httpCode <= 0 || httpCode == HTTP_CODE_NOT_FOUND) {
      invalidate();
    }
    return false;
  }

  responseOut = http.getString();
  http.end();
  return true;
}

bool WemoClient::extractXmlTag(const String &xml, const char *tagName, String &valueOut) {
  const String openTag = String("<") + tagName + ">";
  const String closeTag = String("</") + tagName + ">";

  int startIdx = xml.indexOf(openTag);
  if (startIdx < 0) {
    return false;
  }
  startIdx += openTag.length();

  int endIdx = xml.indexOf(closeTag, startIdx);
  if (endIdx < 0) {
    return false;
  }

  valueOut = xml.substring(startIdx, endIdx);
  valueOut.trim();
  return true;
}
