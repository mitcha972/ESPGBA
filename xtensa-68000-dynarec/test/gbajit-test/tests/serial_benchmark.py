"""Measure sustained gameplay FPS from the same saved state, then return home."""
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
parser.add_argument("--seconds", type=float, default=65)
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
    return wait(pattern, start, 40)

with args.out.open("w", encoding="utf-8") as log:
    try:
        HardReset(connection)(); wait(r"HOME: 2 games;[^\r\n]*[\r\n]",0)
        for game_id in (2,1):
            send(f"select {game_id}\n".encode(),rf"> \[{game_id}\][^\r\n]*[\r\n]")
            send(b"run\n",r"GAME READY:[^\r\n]*[\r\n]")
            send(b"load\n",r"OPTIONS:[^\r\n]*STATE LOADED[^\r\n]*[\r\n]")
            send(b"resume\n",r"GAME RESUMED[^\r\n]*[\r\n]")
            start=len(transcript);end=time.monotonic()+args.seconds
            while time.monotonic()<end:
                data=connection.read(connection.in_waiting or 1)
                if data:
                    value=data.decode("utf-8",errors="replace");transcript+=value;log.write(value);log.flush()
            samples=[]
            for line in re.findall(r"FPS emulated=[^\r\n]+",transcript[start:]):
                values=dict(re.findall(r"(\w+)=([\d.]+)",line));samples.append({key:float(value) for key,value in values.items()})
            assert len(samples)>=5, samples
            settled=samples[1:]
            stats={"game":game_id,"samples":samples,"mean_emulated":sum(x["emulated"] for x in settled)/len(settled),
                   "mean_displayed":sum(x["displayed"] for x in settled)/len(settled),
                   "min_emulated":min(x["emulated"] for x in settled),"max_emulated":max(x["emulated"] for x in settled),
                   "min_internal_free":min(x["internal_free"] for x in settled),
                   "max_internal_free":max(x["internal_free"] for x in settled)}
            report["fps"].append(stats);print(json.dumps(stats),flush=True)
            send(b"exit\n",r"HOME: 2 games;[^\r\n]*[\r\n]")
        assert not re.search(r"Guru Meditation|assert failed|abort\(\) was called|CORRUPT HEAP",transcript)
        report["passed"]=True
    except BaseException as error: report["error"]=str(error)
    finally:
        connection.close();args.out.with_suffix(".json").write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2),flush=True)
raise SystemExit(0 if report["passed"] else 1)
