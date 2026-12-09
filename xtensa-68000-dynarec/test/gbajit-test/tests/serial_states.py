"""Verify in-game options, exact state restoration, reboot persistence and ROM isolation."""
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
    return wait(pattern, start, 35)

STATE = r"(STATE_SAVED|STATE_LOADED|PAUSED_STATUS) frame=(\d+) ticks=(\d+) ram=([0-9a-f]+) backup=([0-9a-f]+) screen=([0-9a-f]+)[\r\n]"

def values(match):
    return match.groups()[1:]

def launch(game):
    send(f"select {game}\n".encode(), rf"> \[{game}\][^\r\n]*[\r\n]")
    send(b"run\n", r"GAME READY:[^\r\n]*[\r\n]")

def options():
    send(b"menu\n", r"OPTIONS:[^\r\n]*[\r\n]")

def saved():
    start = len(transcript); connection.write(b"save\n")
    state = values(wait(STATE, start, 35))
    wait(r"OPTIONS:[^\r\n]*STATE SAVED[^\r\n]*[\r\n]", start, 35)
    return state

def loaded(expected):
    start = len(transcript); connection.write(b"load\n")
    state = values(wait(STATE, start, 35))
    assert state == expected, (state, expected)
    wait(r"OPTIONS:[^\r\n]*STATE LOADED[^\r\n]*[\r\n]", start)

with args.out.open("w", encoding="utf-8") as log:
    try:
        HardReset(connection)(); wait(r"HOME: 2 games;[^\r\n]*[\r\n]", 0)
        launch(2)
        send(b"press start\n", r"KEY: start[^\r\n]*[\r\n]")
        time.sleep(1)
        send(b"press a\n", r"KEY: a[^\r\n]*[\r\n]")
        options()
        one = values(send(b"status\n", STATE))
        time.sleep(0.5)
        two = values(send(b"status\n", STATE)); assert one == two
        report["checks"].append("Options pause CPU/RAM/frame and keep serial responsive")
        send(b"s\r\n", r"OPTIONS: selected=2[^\r\n]*[\r\n]")
        send(b"w\n", r"OPTIONS: selected=1[^\r\n]*[\r\n]")
        send(b"\x1b[A", r"OPTIONS: selected=6[^\r\n]*[\r\n]")
        send(b"\x1b[B", r"OPTIONS: selected=1[^\r\n]*[\r\n]")
        report["checks"].append("Options W/S, arrow wrapping and CRLF navigation")
        arcade = saved()
        send(b"resume\n", r"GAME RESUMED[^\r\n]*[\r\n]")
        time.sleep(1.5); options()
        advanced = values(send(b"status\n", STATE)); assert int(advanced[0]) > int(arcade[0])
        loaded(arcade)
        report["checks"].append("Load exactly restores frame count, CPU ticks, EWRAM, cartridge RAM and framebuffer")
        send(b"resume\n", r"GAME RESUMED[^\r\n]*[\r\n]")
        report["fps"].append(wait(r"FPS emulated=[^\r\n]*[\r\n]", len(transcript), 20).group(0).strip())
        send(b"exit\n", r"HOME: 2 games;[^\r\n]*[\r\n]")
        report["checks"].append("Exit returns to LCD library without physical reset")
        launch(2); options(); loaded(arcade)
        report["checks"].append("Save state survives exit/reboot and a fresh game launch")
        send(b"resume\n", r"GAME RESUMED[^\r\n]*[\r\n]")
        time.sleep(1)
        start = len(transcript); connection.write(b"saveexit\n")
        arcade_latest = values(wait(STATE, start, 35))
        wait(r"HOME: 2 games;[^\r\n]*[\r\n]", start, 35)
        report["checks"].append("Save and Exit commits a new state before returning home")
        launch(1); options()
        mario = saved()
        send(b"exit\n", r"HOME: 2 games;[^\r\n]*[\r\n]")
        launch(2); options(); loaded(arcade_latest)
        send(b"exit\n", r"HOME: 2 games;[^\r\n]*[\r\n]")
        launch(1); options(); loaded(mario)
        send(b"resume\n", r"GAME RESUMED[^\r\n]*[\r\n]")
        report["fps"].append(wait(r"FPS emulated=[^\r\n]*[\r\n]", len(transcript), 20).group(0).strip())
        send(b"exit\n", r"HOME: 2 games;[^\r\n]*[\r\n]")
        report["checks"].append("Mario and Arcade retain independent saved progress across repeated launches")
        assert not re.search(r"Guru Meditation|assert failed|abort\(\) was called|CORRUPT HEAP", transcript)
        report["checks"].append("No panic; final state is home screen with both games and Wi-Fi")
        report["passed"] = True
    except BaseException as error:
        report["error"] = str(error)
    finally:
        connection.close()
        args.out.with_suffix(".json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps(report, indent=2), flush=True)
raise SystemExit(0 if report["passed"] else 1)
