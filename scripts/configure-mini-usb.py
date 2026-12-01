#!/usr/bin/env python3
"""Configura BAKAP Mini por USB sin mostrar contraseñas ni tokens."""
import argparse
import getpass
import json
import sys
import time

import serial


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="/dev/ttyUSB0")
    parser.add_argument("--ssid", required=True)
    parser.add_argument("--api", required=True)
    parser.add_argument("--server-id", type=int, required=True)
    parser.add_argument("--agent-uuid", default="")
    parser.add_argument("--device-token", default="")
    args = parser.parse_args()
    password = getpass.getpass("Contraseña WiFi: ")
    payload = {
        "cmd": "configure",
        "wifiSsid": args.ssid,
        "wifiPassword": password,
        "apiUrl": args.api,
        "serverId": args.server_id,
        "agentUuid": args.agent_uuid,
        "deviceToken": args.device_token,
    }
    with serial.Serial(args.port, 115200, timeout=1) as connection:
        connection.dtr = False
        connection.rts = False
        time.sleep(1)
        connection.write((json.dumps(payload) + "\n").encode())
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            line = connection.readline().decode(errors="replace").strip()
            if '"event":"configured"' in line:
                print("Configuración guardada. El Mini probará WiFi y API.")
                return
            if '"event":"error"' in line:
                print("El Mini rechazó la configuración.", file=sys.stderr)
                raise SystemExit(1)
    raise SystemExit("El Mini no confirmó la configuración.")


if __name__ == "__main__":
    main()
