#!/usr/bin/env python3
"""Run isolated Touch benchmarks via USB; store only benchmark results."""
import argparse
import json
import time
from pathlib import Path
import serial

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port', default='/dev/ttyUSB0')
parser.add_argument('--output', default='/tmp/bakap-touch-isolated-results.json')
parser.add_argument('--sd-only', action='store_true')
parser.add_argument('--network-only', action='store_true')
parser.add_argument('--backup-id')
parser.add_argument('--bytes', type=int, default=23228863)
args = parser.parse_args()
results = []

def receive(port):
    try:
        value = json.loads(port.readline().decode('utf-8', errors='replace'))
        return value if isinstance(value, dict) else {}
    except ValueError:
        return {}

def send(port, command):
    port.write(('\n' + json.dumps(command) + '\n').encode())
    port.flush()

connection = serial.Serial(baudrate=115200, timeout=.5, exclusive=True)
connection.dtr = False
connection.rts = False
connection.port = args.port
with connection as port:
    ready = False
    deadline, last = time.monotonic() + 120, 0
    while time.monotonic() < deadline:
        if time.monotonic() - last >= 8:
            send(port, {'cmd': 'status'})
            last = time.monotonic()
        event = receive(port)
        if event.get('event') == 'status' and event.get('apiOk') and event.get('sdReady'):
            ready = True
            break
    if not ready:
        raise SystemExit('El Mini no confirmó API y SD listas en dos minutos.')
    commands = [
        {'cmd': 'benchmark', 'mode': 'network'},
        {'cmd': 'benchmark', 'mode': 'sd', 'bytes': 23228863, 'blockBytes': 16384, 'dedicated': False},
        {'cmd': 'benchmark', 'mode': 'sd', 'bytes': 23228863, 'blockBytes': 65536, 'dedicated': False},
        {'cmd': 'benchmark', 'mode': 'sd', 'bytes': 23228863, 'blockBytes': 65536, 'dedicated': True},
    ]
    if args.backup_id: commands[0].update(backupId=args.backup_id, bytes=args.bytes)
    if args.network_only: commands = commands[:1]
    elif args.sd_only: commands = commands[1:]
    for command in commands:
        print('Iniciando:', json.dumps(command), flush=True)
        send(port, command)
        deadline = time.monotonic() + 600
        while time.monotonic() < deadline:
            event = receive(port)
            kind = event.get('event', '')
            if kind == 'benchmark-start':
                print(json.dumps(event), flush=True)
            elif kind == 'benchmark-error':
                raise SystemExit('Benchmark falló: ' + json.dumps(event))
            elif kind in ('benchmark-network', 'benchmark-sd'):
                results.append(event)
                Path(args.output).write_text(json.dumps(results, indent=2))
                print(json.dumps(event), flush=True)
                if not event.get('ok'):
                    raise SystemExit('Benchmark no superó comprobación de integridad/tamaño.')
                break
        else:
            raise SystemExit('Tiempo agotado esperando resultado; no se enviarán más comandos.')
print('Resultados:', args.output, flush=True)
