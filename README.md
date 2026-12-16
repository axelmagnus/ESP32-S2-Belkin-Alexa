# ESP32-S2 Belkin Alexa

Local **Matter-to-WeMo bridge** running on an **Adafruit ESP32-S2** so you can control a **Belkin WeMo Switch (`F7C027de`)** from **Amazon Alexa** after Belkin shut down WeMo cloud services and app support on January 31, 2026.

## How It Works

```text
Alexa Voice / App  <──(Matter over Wi-Fi/IPv6)──>  Adafruit ESP32-S2  <──(Local UPnP/SOAP HTTP)──>  Belkin F7C027de
                                                         │
                                              SSDP Auto-Discovery +
                                              4s Physical State Sync
```

1. **Belkin F7C027de** still exposes a local UPnP/SOAP HTTP API (`http://<WEMO_IP>:49153/upnp/control/basicevent1`) on your 2.4 GHz Wi-Fi LAN — no Belkin cloud required.
2. **Adafruit ESP32-S2** joins the same 2.4 GHz Wi-Fi network and acts as an official **Matter On/Off Plug-in Unit** (`MatterOnOffPlugin`).
3. Because the ESP32-S2 has Wi-Fi without Bluetooth Low Energy (BLE), it uses **On-Network Matter Commissioning**: the ESP32-S2 joins your Wi-Fi first, then your Alexa Echo / Alexa App pairs with it directly over your LAN using the printed pairing code or QR code.
4. Turning the plug on/off via Alexa sends a local SOAP `SetBinaryState` command to the F7C027de. Pressing the physical button on the F7C027de is synced back to Alexa every 4 seconds via `GetBinaryState`.

---

## Requirements

- **Board:** Any Adafruit ESP32-S2 board (e.g., *Adafruit Feather ESP32-S2*, *Feather ESP32-S2 TFT / Reverse TFT*, *QT Py ESP32-S2*, or *Metro ESP32-S2*).
- **Smart Plug:** Belkin WeMo Switch (`F7C027de`) on your 2.4 GHz Wi-Fi network.
- **Alexa Hub:** A Matter-compatible Amazon Echo device on the **same local network/subnet**.
- **Software:** Arduino IDE 2.x (or `arduino-cli`) with **ESP32 Arduino Core >= 3.1** (tested with `esp32:esp32 4.0.0`).

---

## Step 1: Make Sure the Belkin F7C027de Is on Your Wi-Fi

### If your F7C027de is already connected to your home Wi-Fi
Verify you can discover and control it locally from your computer:

```bash
python3 scripts/wemo_tool.py discover
python3 scripts/wemo_tool.py on
python3 scripts/wemo_tool.py off
```

### If your F7C027de was factory-reset (no WeMo app needed)
1. Put the F7C027de into setup mode (it broadcasts an open Wi-Fi network named `WeMo.Switch.XXX`).
2. Connect your computer to that `WeMo.Switch.XXX` Wi-Fi network.
3. Install `pywemo` and send your **2.4 GHz** Wi-Fi credentials:

```bash
pip3 install pywemo
python3 scripts/provision_wemo.py --ssid "Your24GHzWiFi" --password "YourWiFiPassword"
```

4. Reconnect your computer to your home Wi-Fi and verify with `python3 scripts/wemo_tool.py discover`.

---

## Step 2: Configure and Flash the Adafruit ESP32-S2

### 1. Set your Wi-Fi credentials
Copy [`firmware/esp32_s2_wemo_bridge/config_local.example.h`](firmware/esp32_s2_wemo_bridge/config_local.example.h) to `firmware/esp32_s2_wemo_bridge/config_local.h` (gitignored) and fill in your **2.4 GHz** `WIFI_SSID` and `WIFI_PASSWORD` (or edit `config.h` directly):

```cpp
#define WIFI_SSID     "Your24GHzWiFiName"
#define WIFI_PASSWORD "YourWiFiPassword"
```

Optional overrides in `config_local.h`:
- `WEMO_IP`: Leave unset to auto-discover via SSDP, or set `"192.168.1.50"` to pin a static IP.
- `WEMO_FRIENDLY_NAME`: Set if you have multiple WeMo switches on the same LAN.

### 2. Flash with Arduino IDE
1. Open [`firmware/esp32_s2_wemo_bridge/esp32_s2_wemo_bridge.ino`](firmware/esp32_s2_wemo_bridge/esp32_s2_wemo_bridge.ino).
2. Under **Tools -> Board**, pick your Adafruit ESP32-S2 board (e.g., *Adafruit Feather ESP32-S2* or *Adafruit QT Py ESP32-S2*).
3. Set these **Tools** options (critical for Matter on 4 MB flash):
   - **Partition Scheme:** `Matter 4MB with spiffs` (or `Huge APP (3MB No OTA/1MB SPIFFS)`)
   - **USB CDC On Boot:** `Enabled`
   - **Erase All Flash Before Sketch Upload:** `Enabled` (recommended on first flash)
4. Click **Upload**. *(Tip: if the board doesn't enter bootloader automatically, hold `BOOT`, tap `RESET`, then release `BOOT`.)*

### Or flash with `arduino-cli`
Example for *Adafruit Feather ESP32-S2* (adjust FQBN for `adafruit_qtpy_esp32s2`, `adafruit_metro_esp32s2`, etc.):

```bash
arduino-cli compile --fqbn esp32:esp32:adafruit_feather_esp32s2:PartitionScheme=matter,CDCOnBoot=cdc firmware/esp32_s2_wemo_bridge
arduino-cli upload -p /dev/cu.usbmodem* --fqbn esp32:esp32:adafruit_feather_esp32s2:PartitionScheme=matter,CDCOnBoot=cdc firmware/esp32_s2_wemo_bridge
```

---

## Step 3: Pair with Amazon Alexa (Matter)

1. Open the **Serial Monitor** at **115200 baud** (`arduino-cli monitor -p /dev/cu.usbmodem* -c baudrate=115200`).
2. Once the ESP32-S2 connects to Wi-Fi, it prints:
   - **Manual Pairing Code** (11-digit number)
   - **QR Code URL** (open in a browser if you prefer scanning)
3. On your phone, ensure you are on the **same Wi-Fi network** as your Echo and ESP32-S2:
   - Open the **Amazon Alexa** app.
   - Tap **Devices** -> **`+`** -> **Add Device** -> **Matter** -> **Yes** (it has a Matter logo).
   - Tap **Try Numeric Code Instead** and enter the 11-digit pairing code (or scan the QR code from the URL).
   - Alexa discovers the ESP32-S2 on your local network, pairs it, and adds it as a plug you can rename (e.g., *"Living Room Lamp"*).

> **Note:** On first boot before commissioning, `matterWaitUntilReady()` waits up to 5 minutes for pairing before restarting cleanly. If you need the pairing code printed again, type `pair` in the Serial Monitor.

---

## Serial Console & Resetting

Open Serial Monitor at `115200` baud and type any command:

| Command | Action |
| --- | --- |
| `status` | Show Wi-Fi, Matter commissioning/CASE status, and WeMo state |
| `on` / `off` / `toggle` | Control the Belkin F7C027de directly and sync Matter |
| `discover` | Re-run SSDP discovery for the Belkin F7C027de |
| `pair` | Reprint the Matter manual pairing code and QR URL |
| `reset` | Decommission Matter fabric (to re-pair with another account) |
| `help` | List commands |

You can also **hold the board's `BOOT` button for 5 seconds** to decommission Matter.

---

## Troubleshooting

- **Alexa fails to find the Matter device:**
  - Make sure your phone, Echo, ESP32-S2, and F7C027de are all on the **same subnet** (no Guest Wi-Fi / AP isolation).
  - Matter relies on **mDNS** and **IPv6 link-local** (`fe80::`) on your LAN; ensure multicast / mDNS isn't blocked by your router.
- **`No matching Belkin WeMo switch answered SSDP`:**
  - Verify the F7C027de responds on your LAN with `python3 scripts/wemo_tool.py discover`.
  - If your router blocks SSDP multicast, find the plug's IP in your router DHCP table and set `#define WEMO_IP "192.168.x.x"` in `config_local.h`.
- **`Sketch too large` compile error:**
  - Confirm **Partition Scheme** is set to `Matter 4MB with spiffs` or `Huge APP (3MB No OTA/1MB SPIFFS)`.
