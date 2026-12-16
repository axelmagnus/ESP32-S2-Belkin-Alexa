# ESP32-S2 Belkin Alexa

Local **Matter-to-WeMo bridge** running on an **Adafruit ESP32-S2** so you can control a **Belkin WeMo Switch (`F7C027de`)** from **Amazon Alexa** after Belkin shut down WeMo cloud services and app support on January 31, 2026.

## How It Works

```text
Alexa Voice / App  <──(Matter over Wi-Fi/IPv6)──>  Adafruit ESP32-S2  <──(Local UPnP/SOAP HTTP)──>  Belkin F7C027de
                                                         │
                                              SSDP Auto-Discovery +
                                              4s Physical State Sync +
                                              Web Dashboard (port 80)
```

1. **Belkin F7C027de** still exposes a local UPnP/SOAP HTTP API (`http://<WEMO_IP>:49153/upnp/control/basicevent1`) on your 2.4 GHz Wi-Fi LAN — no Belkin cloud required.
2. **Adafruit ESP32-S2** joins the same 2.4 GHz Wi-Fi network and acts as an official **Matter On/Off Plug-in Unit** (`MatterOnOffPlugin`).
3. Because the ESP32-S2 has Wi-Fi without Bluetooth Low Energy (BLE), it uses **On-Network Matter Commissioning**: the ESP32-S2 joins your Wi-Fi first, then your Alexa Echo / Alexa App pairs with it directly over your LAN.
4. Turning the plug on/off via Alexa sends a local SOAP `SetBinaryState` command to the F7C027de. Pressing the physical button on the F7C027de is synced back to Alexa every 4 seconds via `GetBinaryState`.

---

## Requirements

- **Board:** Any Adafruit ESP32-S2 board (e.g., *Adafruit Feather ESP32-S2*, *Feather ESP32-S2 TFT / Reverse TFT*, *QT Py ESP32-S2*, or *Metro ESP32-S2*).
- **Smart Plug:** Belkin WeMo Switch (`F7C027de`) on your 2.4 GHz Wi-Fi network.
- **Alexa Hub:** A Matter-compatible Amazon Echo device on the **same local network/subnet**.
- **Software:** Arduino IDE 2.x (or `arduino-cli`) with **ESP32 Arduino Core >= 3.1** (compile-verified with `esp32:esp32 4.0.0`).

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
3. Set these **Tools** options (**required** on ESP32-S2 so Matter fits in internal `.dram0.bss` SRAM):
   - **Partition Scheme:** `Matter 4MB with spiffs`
   - **USB CDC On Boot:** `Disabled` *(TinyUSB CDC + Matter exceeds ESP32-S2 static DRAM; use the built-in web dashboard instead of USB Serial)*
   - **PSRAM:** `Disabled` *(SPIRAM static tables overflow `.dram0.bss` when combined with Matter)*
   - **Upload Mode:** `Internal USB`
   - **Erase All Flash Before Sketch Upload:** `Enabled` (recommended on first flash)
4. Put the board into ROM bootloader mode: **hold `BOOT` (`D0`), tap `RESET`, then release `BOOT`**.
5. Select the port and click **Upload**, then press **`RESET`** once flashing finishes.

### Or flash with `arduino-cli`
Example for *Adafruit Feather ESP32-S2* (swap `adafruit_feather_esp32s2` for `adafruit_qtpy_esp32s2` or `adafruit_metro_esp32s2` as needed):

```bash
arduino-cli compile --fqbn esp32:esp32:adafruit_feather_esp32s2:PartitionScheme=matter,CDCOnBoot=default,PSRAM=disabled firmware/esp32_s2_wemo_bridge
# Hold BOOT + tap RESET on the board, then run:
arduino-cli upload -p /dev/cu.usbmodem* --fqbn esp32:esp32:adafruit_feather_esp32s2:PartitionScheme=matter,CDCOnBoot=default,PSRAM=disabled firmware/esp32_s2_wemo_bridge
```

---

## Step 3: Pair with Amazon Alexa (Matter)

1. Find the ESP32-S2's IP address in your router's DHCP list (hostname `esp32-wemo-bridge`) and open **`http://<ESP32_IP>/`** in a web browser.
   - The dashboard shows your **Manual Pairing Code** (Arduino Matter default test code is `34970112332`), an **Open Matter QR Code** link, WeMo discovery status, and manual ON/OFF test buttons.
2. On your phone (connected to the **same Wi-Fi network** as your Echo and ESP32-S2):
   - Open the **Amazon Alexa** app.
   - Tap **Devices** -> **`+`** -> **Add Device** -> **Matter** -> **Yes** (it has a Matter logo).
   - Tap **Try Numeric Code Instead** and enter the 11-digit pairing code shown on `http://<ESP32_IP>/` (or open the QR code link on your computer and scan it).
   - Alexa discovers the ESP32-S2 on your local network, pairs it, and adds it as a plug you can rename (e.g., *"Living Room Lamp"*).

---

## Resetting / Re-Pairing

- **From the web dashboard:** Click **Reset Matter Pairing** at `http://<ESP32_IP>/`.
- **From hardware:** Hold the board's **`BOOT` (`D0`) button for 5 seconds** to decommission the Matter fabric.

---

## Troubleshooting

- **`.dram0.bss will not fit in region dram0_0_seg` compile error:**
  - Make sure **both** `USB CDC On Boot` and `PSRAM` are set to **`Disabled`** and **Partition Scheme** is **`Matter 4MB with spiffs`**.
- **Board port disappears after flashing:**
  - Expected because `USB CDC On Boot` is `Disabled` to save DRAM. Check the bridge via `http://<ESP32_IP>/` in your browser, and hold `BOOT` + tap `RESET` whenever you want to upload new firmware.
- **Alexa fails to find the Matter device:**
  - Make sure your phone, Echo, ESP32-S2, and F7C027de are all on the **same subnet** (no Guest Wi-Fi / AP isolation).
  - Matter relies on **mDNS** and **IPv6 link-local** (`fe80::`) on your LAN; ensure multicast / mDNS isn't blocked by your router.
- **`Not discovered yet` for the WeMo switch:**
  - Verify the F7C027de responds on your LAN with `python3 scripts/wemo_tool.py discover`.
  - If your router blocks SSDP multicast, find the plug's IP in your router DHCP table and set `#define WEMO_IP "192.168.x.x"` in `config_local.h`.
