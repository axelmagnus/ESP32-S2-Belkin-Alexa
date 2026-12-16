#pragma once

// Optional local override file (gitignored). Copy config_local.example.h to
// config_local.h and fill in your credentials to keep secrets out of Git.
#if __has_include("config_local.h")
#include "config_local.h"
#endif

// ---------------------------------------------------------------------------
// Wi-Fi Configuration (2.4 GHz network shared with your Belkin F7C027de & Echo)
// ---------------------------------------------------------------------------
#ifndef WIFI_SSID
#define WIFI_SSID "YOUR_WIFI_SSID"
#endif

#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#endif

// ---------------------------------------------------------------------------
// Belkin WeMo F7C027de Target Configuration
// ---------------------------------------------------------------------------
// Leave WEMO_IP empty ("") to automatically find your F7C027de via SSDP.
// Set a static IP (e.g., "192.168.1.50") if multicast/SSDP is blocked or you
// want to skip discovery.
#ifndef WEMO_IP
#define WEMO_IP ""
#endif

// Leave WEMO_PORT as 0 to auto-detect (SSDP LOCATION port, or probes 49153..49155).
#ifndef WEMO_PORT
#define WEMO_PORT 0
#endif

// Optional: if you have multiple WeMo switches on the same LAN, enter the exact
// friendly name of the target F7C027de (case-insensitive). Leave "" for first match.
#ifndef WEMO_FRIENDLY_NAME
#define WEMO_FRIENDLY_NAME ""
#endif

// ---------------------------------------------------------------------------
// Matter Device Identity (shown during Alexa / Matter commissioning)
// ---------------------------------------------------------------------------
#ifndef MATTER_VENDOR_NAME
#define MATTER_VENDOR_NAME "Belkin Bridge"
#endif

#ifndef MATTER_PRODUCT_NAME
#define MATTER_PRODUCT_NAME "ESP32-S2 WeMo Switch"
#endif

#ifndef MATTER_DEVICE_NAME
#define MATTER_DEVICE_NAME "WeMo Plug"
#endif

// ---------------------------------------------------------------------------
// Timing & Polling
// ---------------------------------------------------------------------------
// How often (ms) to poll the F7C027de so physical button presses sync to Alexa.
#ifndef WEMO_POLL_INTERVAL_MS
#define WEMO_POLL_INTERVAL_MS 4000UL
#endif

// Grace period (ms) after sending an Alexa command before polling resumes,
// preventing stale polls from overwriting an in-flight toggle.
#ifndef WEMO_POLL_COOLDOWN_MS
#define WEMO_POLL_COOLDOWN_MS 3500UL
#endif

// HTTP request timeout (ms) when talking to the WeMo switch over LAN.
#ifndef WEMO_HTTP_TIMEOUT_MS
#define WEMO_HTTP_TIMEOUT_MS 2500
#endif

// Serial baud rate for USB CDC console & Matter pairing codes.
#ifndef SERIAL_BAUD_RATE
#define SERIAL_BAUD_RATE 115200
#endif
