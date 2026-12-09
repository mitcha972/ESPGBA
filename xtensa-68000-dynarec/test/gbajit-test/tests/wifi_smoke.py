"""Windows hardware checks; temporarily join the ESP32 AP and restore home Wi-Fi.

Run with the IDF Python environment. The ROM is streamed from its original path;
no game data is added to the repository. Results go under the ignored build tree.
"""
import argparse
import http.client
import json
from pathlib import Path
import re
import socket
import subprocess
import time
import traceback
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[1]
ADDRESS = "192.168.4.1"
PROFILE = "GBA-Emulator-Test"
PROFILE_XML = '''<?xml version="1.0"?>
<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1">
<name>GBA-Emulator-Test</name><SSIDConfig><SSID><name>GBA-Emulator</name></SSID></SSIDConfig>
<connectionType>ESS</connectionType><connectionMode>manual</connectionMode>
<MSM><security><authEncryption><authentication>WPA2PSK</authentication><encryption>AES</encryption>
<useOneX>false</useOneX></authEncryption><sharedKey><keyType>passPhrase</keyType>
<protected>false</protected><keyMaterial>gba-upload</keyMaterial></sharedKey></security></MSM>
</WLANProfile>'''


def wlan(*args):
    result = subprocess.run(["netsh", "wlan", *args], capture_output=True, text=True, timeout=20)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout


def request(method, path, data=None, headers=None):
    connection = http.client.HTTPConnection(ADDRESS, timeout=30)
    try:
        connection.request(method, path, body=data, headers=headers or {})
        response = connection.getresponse()
        return response.status, response.read()
    finally:
        connection.close()


def status():
    code, body = request("GET", "/api/rom")
    assert code == 200, (code, body)
    return json.loads(body)


def connect(interface):
    wlan("connect", f"name={PROFILE}", "ssid=GBA-Emulator", f"interface={interface}")
    deadline = time.monotonic() + 35
    last_error = None
    while time.monotonic() < deadline:
        try:
            with socket.create_connection((ADDRESS, 80), timeout=2):
                return status()
        except (OSError, http.client.HTTPException) as error:
            last_error = error
            time.sleep(1)
    raise RuntimeError(f"ESP32 AP did not become reachable: {last_error}")


def upload_headers(name, size):
    return {"Content-Type": "application/octet-stream", "X-ROM-Name": quote(name, safe=""),
            "Content-Length": str(size)}


def upload_file(path):
    size = path.stat().st_size
    connection = http.client.HTTPConnection(ADDRESS, timeout=30)
    start = time.monotonic()
    try:
        connection.putrequest("POST", "/api/rom")
        for name, value in upload_headers(path.name, size).items():
            connection.putheader(name, value)
        connection.endheaders()
        sent = 0
        with path.open("rb") as rom:
            while chunk := rom.read(65536):
                connection.send(chunk)
                sent += len(chunk)
                if sent % 1048576 == 0:
                    print(f"ROM sent {sent}/{size} bytes", flush=True)
        response = connection.getresponse()
        body = response.read().decode("utf-8", errors="replace")
        assert response.status == 200, (response.status, body)
        return time.monotonic() - start
    finally:
        connection.close()


def upload_checks(rom, report):
    before = status()
    code, html = request("GET", "/")
    assert code == 200 and b"Upload to library" in html and b'id="library"' in html
    assert b"/api/play" not in html
    report["checks"].append("library page served without browser launch action")
    for name, size, expected in [("._sidecar.gba", 192, 400), ("oversized.gba", before["capacity"] + 1, 413)]:
        code, body = request("POST", "/api/rom", b"x", upload_headers(name, size))
        assert code == expected, (code, body)
        assert status() == before
    report["checks"].append("metadata and oversized files rejected without changing library")
    if before["largest_free"] >= 4096:
        fixture = bytearray(512)
        fixture[:4] = bytes.fromhex("feffffea")
        fixture[0xb2] = 0x96
        fixture[0xbd] = (-sum(fixture[0xa0:0xbd]) - 0x19) & 255
        code, body = request("POST", "/api/rom", fixture, upload_headers("library-test.gba", len(fixture)))
        assert code == 200, (code, body)
        saved = status()
        game = next(g for g in saved["games"] if g["name"] == "library-test.gba")
        assert game["size"] == 512 and saved["free"] == before["free"] - 4096
        code, body = request("DELETE", "/api/rom", headers={"X-ROM-ID":str(game["id"])})
        assert code == 200 and status() == before, (code, body)
        report["checks"].append("verified upload stays in home mode; deletion restores free space")
        connection = http.client.HTTPConnection(ADDRESS, timeout=30)
        connection.putrequest("POST", "/api/rom")
        for key, value in upload_headers("interrupted.gba", 3001).items(): connection.putheader(key, value)
        connection.endheaders(); connection.send(fixture[:192]); connection.close()
        time.sleep(1)
        assert status() == before
        report["checks"].append("interrupted upload preserves every saved game")
    if not any(g["name"] == rom.name for g in before["games"]):
        seconds = upload_file(rom)
        report["upload_seconds"] = round(seconds, 3)
    after = status()
    game = next(g for g in after["games"] if g["name"] == rom.name)
    assert game["size"] == rom.stat().st_size
    for old in before["games"]: assert old in after["games"]
    report["checks"].append("new game stored alongside existing games; AP remains available")
    if not after["largest_free"]:
        code, body = request("POST", "/api/rom", b"x", upload_headers("no-space.gba", 512))
        assert code == 507 and status() == after, (code, body)
        report["checks"].append("full-storage upload rejected before flash writes")
    report["library"] = after


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, required=True)
    parser.add_argument("--interface", default="Wi-Fi")
    parser.add_argument("--restore-profile", required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    if not args.rom.is_file(): parser.error("The actual ROM must exist before changing Wi-Fi.")
    args.report.parent.mkdir(parents=True, exist_ok=True)
    profile = args.report.parent / "gba-test-wifi.xml"
    profile.write_text(PROFILE_XML, encoding="utf-8")
    report = {"checks":[], "passed":False, "wifi_restored":False}
    try:
        wlan("add", "profile", f"filename={profile}", "user=current")
        print("Joining ESP32 AP; home Wi-Fi will be restored in finally.", flush=True)
        report["initial"] = connect(args.interface)
        upload_checks(args.rom, report)
        report["passed"] = True
    except BaseException as error:
        report["error"] = str(error)
        report["traceback"] = traceback.format_exc()
    finally:
        try:
            wlan("connect", f"name={args.restore_profile}", f"interface={args.interface}")
            for _ in range(25):
                output = wlan("show", "interfaces")
                if re.search(r"^\s*Profile\s*:\s*" + re.escape(args.restore_profile) + r"\s*$", output, re.M):
                    report["wifi_restored"] = True
                    break
                time.sleep(1)
        except BaseException as error:
            report["restore_error"] = str(error)
        args.report.write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps(report, indent=2), flush=True)
    raise SystemExit(0 if report["passed"] and report["wifi_restored"] else 1)


if __name__ == "__main__":
    main()
