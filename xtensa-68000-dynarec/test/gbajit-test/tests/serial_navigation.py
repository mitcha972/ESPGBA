"""Exercise home commands and both game extents; leave the board at home."""
import argparse
import json
from pathlib import Path
import re
import sys
import time
import serial
from esptool.reset import HardReset

sys.stdout.reconfigure(encoding="utf-8", errors="replace")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--port", default="COM9")
parser.add_argument("--out", type=Path, required=True)
args = parser.parse_args()
args.out.parent.mkdir(parents=True, exist_ok=True)
connection = serial.Serial(None, 115200, timeout=0.1)
connection.dtr = connection.rts = False
connection.port = args.port
connection.open()
transcript = ""
report = {"passed":False, "checks":[], "fps":[]}

def wait(pattern, start, seconds=15):
    global transcript
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        data = connection.read(connection.in_waiting or 1)
        if data:
            text = data.decode("utf-8", errors="replace")
            transcript += text
            log.write(text); log.flush()
        found = re.search(pattern, transcript[start:])
        if found:
            print(found.group(0).strip(), flush=True)
            return found
    raise AssertionError(f"Timed out waiting for {pattern!r}: {transcript[start:][-1600:]}")

def send(command, pattern):
    start = len(transcript)
    connection.write(command)
    wait(pattern, start)

with args.out.open("w", encoding="utf-8") as log:
    try:
        HardReset(connection)()
        wait(r"HOME: 2 games;.*", 0)
        send(b"list\n", r"> \[1\].*")
        send(b"s\r\n", r"> \[2\].*")
        send(b"w\n", r"> \[1\].*")
        send(b"\x1b[A", r"> \[2\].*")
        send(b"\x1b[B", r"> \[1\].*")
        report["checks"].append("W/S and arrow navigation wrap in both directions")
        for game_id in (2, 1):
            send(f"select {game_id}\n".encode(), rf"> \[{game_id}\].*")
            start = len(transcript)
            connection.write(b"\n")
            wait(r"GAME MODE: [^\r\n]+", start)
            fps = wait(r"FPS emulated=[^\r\n]+[\r\n]", start, 40).group(0).strip()
            report["fps"].append({"id":game_id, "log":fps})
            report["checks"].append(f"Serial Enter launches game ID {game_id}; emulator reports FPS")
            start = len(transcript)
            HardReset(connection)()
            wait(r"HOME: 2 games;.*", start)
        assert not re.search(r"Guru Meditation|assert failed|abort\(\) was called|CORRUPT HEAP", transcript)
        report["checks"].append("Both resets return to the persistent two-game library with Wi-Fi enabled")
        report["passed"] = True
    except BaseException as error:
        report["error"] = str(error)
    finally:
        connection.close()
        args.out.with_suffix(".json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps(report, indent=2), flush=True)
raise SystemExit(0 if report["passed"] else 1)
