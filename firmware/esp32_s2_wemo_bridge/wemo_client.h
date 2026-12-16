#pragma once

#include <Arduino.h>
#include <IPAddress.h>

/**
 * Local UPnP/SOAP + SSDP client for Belkin WeMo switches (including F7C027de).
 * Communicates directly over the local 2.4 GHz LAN without Belkin cloud servers.
 */
class WemoClient {
public:
  /**
   * Configure optional static IP, port hint, and friendly-name filter.
   */
  void configure(const char *staticIp, uint16_t portHint, const char *friendlyNameFilter);

  /**
   * Ensure a WeMo endpoint (IP + UPnP port) is resolved.
   * Uses static IP probing if configured, otherwise performs SSDP M-SEARCH.
   */
  bool ensureEndpoint();

  /**
   * Force fresh discovery (SSDP or static IP probe) regardless of cached endpoint.
   */
  bool discover();

  /**
   * Query current relay state via GetBinaryState SOAP action.
   */
  bool getBinaryState(bool &isOn);

  /**
   * Set relay state via SetBinaryState SOAP action (1 = ON, 0 = OFF).
   */
  bool setBinaryState(bool turnOn);

  /**
   * Clear cached IP/port so the next call re-discovers the switch.
   */
  void invalidate();

  bool hasEndpoint() const { return _resolved; }
  IPAddress ip() const { return _ip; }
  uint16_t port() const { return _port; }
  const String &friendlyName() const { return _friendlyName; }

private:
  bool probeStaticIp();
  bool discoverViaSsdp();
  bool parseLocationHeader(const String &packet, IPAddress &outIp, uint16_t &outPort, String &outPath);
  bool fetchSetupFriendlyName(const IPAddress &ip, uint16_t port, const String &path, String &outName);
  bool sendSoapAction(const char *action, const String &bodyXml, String &responseOut);
  static bool extractXmlTag(const String &xml, const char *tagName, String &valueOut);

  String _staticIp;
  uint16_t _portHint = 0;
  String _friendlyNameFilter;

  bool _resolved = false;
  IPAddress _ip;
  uint16_t _port = 49153;
  String _friendlyName;
};
