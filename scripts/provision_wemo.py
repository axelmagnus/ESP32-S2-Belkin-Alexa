#!/usr/bin/env python3
"""
Provision a factory-reset Belkin WeMo F7C027de onto 2.4 GHz Wi-Fi without the WeMo app.

Usage:
  1. Factory-reset the F7C027de (hold the restore button or power-cycle per Belkin manual)
     until it broadcasts an open Wi-Fi network like "WeMo.Switch.XXX".
  2. Connect your computer to that "WeMo.Switch.XXX" Wi-Fi network.
  3. Install pywemo:  pip3 install pywemo
  4. Run:             python3 scripts/provision_wemo.py --ssid "Your24GHzWiFi" --password "YourPassword"
"""

import argparse
import sys


def main() -> None:
    parser = argparse.ArgumentParser(description="Configure Wi-Fi on a Belkin WeMo without the app.")
    parser.add_argument("--ssid", required=True, help="2.4 GHz Wi-Fi network name (SSID)")
    parser.add_argument("--password", required=True, help="Wi-Fi password")
    parser.add_argument("--ip", default="10.22.22.1", help="WeMo setup AP IP (default: 10.22.22.1)")
    args = parser.parse_args()

    try:
        import pywemo
    except ImportError:
        print("Missing dependency: pywemo. Install it with: pip3 install pywemo", file=sys.stderr)
        sys.exit(1)

    print(f"Connecting to WeMo setup endpoint at {args.ip}...")
    url = pywemo.setup_url_for_address(args.ip)
    device = pywemo.discovery.device_from_description(url)
    if device is None:
        print(f"Could not find a WeMo device at {args.ip}. Make sure you joined its setup Wi-Fi.", file=sys.stderr)
        sys.exit(1)

    print(f"Found device: {device}")
    print(f"Sending 2.4 GHz Wi-Fi credentials for '{args.ssid}'...")
    result = device.setup(ssid=args.ssid, password=args.password)
    print(f"Setup response: {result}")
    print("Reconnect your computer to your home Wi-Fi, then run 'python3 scripts/wemo_tool.py discover' to verify.")


if __name__ == "__main__":
    main()
