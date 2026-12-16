#!/usr/bin/env python3
"""Zero-dependency CLI tool to discover and control Belkin WeMo switches (F7C027de) on LAN."""

import argparse
import re
import socket
import sys
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET
from urllib.parse import urlparse

SSDP_ADDR = "239.255.255.250"
SSDP_PORT = 1900
WEMO_ST = "urn:Belkin:device:controllee:1"
SOAP_SERVICE = "urn:Belkin:service:basicevent:1"


def discover_wemos(timeout: float = 2.5) -> list[dict]:
    """Send SSDP M-SEARCH and return discovered Belkin WeMo switches."""
    msg = (
        "M-SEARCH * HTTP/1.1\r\n"
        f"HOST: {SSDP_ADDR}:{SSDP_PORT}\r\n"
        'MAN: "ssdp:discover"\r\n'
        "MX: 2\r\n"
        f"ST: {WEMO_ST}\r\n\r\n"
    ).encode("utf-8")

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.settimeout(timeout)
    sock.sendto(msg, (SSDP_ADDR, SSDP_PORT))

    seen_locations = set()
    devices = []
    try:
        while True:
            data, addr = sock.recvfrom(4096)
            text = data.decode("utf-8", errors="replace")
            match = re.search(r"^LOCATION:\s*(.+)$", text, re.IGNORECASE | re.MULTILINE)
            if not match:
                continue
            location = match.group(1).strip()
            if location in seen_locations:
                continue
            seen_locations.add(location)

            parsed = urlparse(location)
            friendly_name = fetch_friendly_name(location) or "Unknown WeMo"
            devices.append(
                {
                    "ip": parsed.hostname or addr[0],
                    "port": parsed.port or 49153,
                    "location": location,
                    "friendly_name": friendly_name,
                }
            )
    except socket.timeout:
        pass
    finally:
        sock.close()
    return devices


def fetch_friendly_name(setup_url: str) -> str | None:
    try:
        with urllib.request.urlopen(setup_url, timeout=2.5) as resp:
            xml_data = resp.read()
        root = ET.fromstring(xml_data)
        for elem in root.iter():
            if elem.tag.endswith("friendlyName") and elem.text:
                return elem.text.strip()
    except Exception:
        return None
    return None


def soap_call(ip: str, port: int, action: str, inner_xml: str = "") -> str:
    url = f"http://{ip}:{port}/upnp/control/basicevent1"
    body = (
        '<?xml version="1.0" encoding="utf-8"?>'
        '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
        's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">'
        "<s:Body>"
        f'<u:{action} xmlns:u="{SOAP_SERVICE}">{inner_xml}</u:{action}>'
        "</s:Body>"
        "</s:Envelope>"
    ).encode("utf-8")

    req = urllib.request.Request(
        url,
        data=body,
        method="POST",
        headers={
            "Content-Type": 'text/xml; charset="utf-8"',
            "SOAPACTION": f'"{SOAP_SERVICE}#{action}"',
        },
    )
    with urllib.request.urlopen(req, timeout=3.0) as resp:
        return resp.read().decode("utf-8", errors="replace")


def get_state(ip: str, port: int) -> bool:
    resp = soap_call(ip, port, "GetBinaryState")
    match = re.search(r"<BinaryState>([^<]+)</BinaryState>", resp)
    if not match:
        raise RuntimeError(f"Unexpected SOAP response: {resp}")
    return int(match.group(1).split("|")[0]) != 0


def set_state(ip: str, port: int, turn_on: bool) -> None:
    soap_call(ip, port, "SetBinaryState", f"<BinaryState>{1 if turn_on else 0}</BinaryState>")


def resolve_target(args) -> tuple[str, int]:
    if args.ip:
        return args.ip, args.port
    devices = discover_wemos()
    if not devices:
        print("No Belkin WeMo switches found on the local network.", file=sys.stderr)
        sys.exit(1)
    target = devices[0]
    print(f"Using '{target['friendly_name']}' at {target['ip']}:{target['port']}")
    return target["ip"], target["port"]


def main() -> None:
    parser = argparse.ArgumentParser(description="Discover and control Belkin F7C027de over LAN.")
    parser.add_argument("command", choices=["discover", "status", "on", "off"], help="Action to run")
    parser.add_argument("--ip", help="Skip SSDP discovery and target this switch IP")
    parser.add_argument("--port", type=int, default=49153, help="WeMo UPnP port (default: 49153)")
    args = parser.parse_args()

    if args.command == "discover":
        devices = discover_wemos()
        if not devices:
            print("No Belkin WeMo devices responded to SSDP.")
            sys.exit(1)
        for d in devices:
            try:
                state_str = "ON" if get_state(d["ip"], d["port"]) else "OFF"
            except Exception as exc:
                state_str = f"error ({exc})"
            print(f"- {d['friendly_name']} | {d['ip']}:{d['port']} | state={state_str}")
        return

    ip, port = resolve_target(args)
    if args.command == "status":
        print("ON" if get_state(ip, port) else "OFF")
    elif args.command == "on":
        set_state(ip, port, True)
        print("Switched ON")
    elif args.command == "off":
        set_state(ip, port, False)
        print("Switched OFF")


if __name__ == "__main__":
    main()
