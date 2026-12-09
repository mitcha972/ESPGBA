"""Capture COM9 boot/FPS logs without toggling reset unless explicitly requested."""
import argparse
from pathlib import Path
import time
import sys
import serial
from esptool.reset import HardReset
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--port", default="COM9")
parser.add_argument("--seconds", type=float, default=15)
parser.add_argument("--reset", action="store_true")
parser.add_argument("--out", type=Path, required=True)
args = parser.parse_args()
args.out.parent.mkdir(parents=True, exist_ok=True)
connection = serial.Serial(port=None, baudrate=115200, timeout=0.2)
connection.dtr = connection.rts = False
connection.port = args.port
connection.open()
try:
    if args.reset:
        HardReset(connection)()
    end = time.monotonic() + args.seconds
    with args.out.open("wb") as log:
        print(f"Capturing {args.port} for {args.seconds}s to {args.out}", flush=True)
        while time.monotonic() < end:
            data = connection.read(connection.in_waiting or 1)
            if data:
                log.write(data)
                log.flush()
                print(data.decode("utf-8", errors="replace"), end="", flush=True)
finally:
    connection.close()
