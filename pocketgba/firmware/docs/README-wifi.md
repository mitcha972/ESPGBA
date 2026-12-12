# Wi-Fi setup and changing networks

PocketGBA connects to a remembered home network while the library is open.
The LCD Wi-Fi settings screen shows its current browser address. Your phone or PC
uses the same LAN, opens that address, uploads a `.gba`, then chooses **Play**.
Wi-Fi and HTTP shut down before gameplay; **Exit to Library** returns to the
library and reconnects. The game runs on the ESP, rather than streaming over Wi-Fi.

## Connect somewhere else

1. In the library, click joystick Center/Options, or type `settings` + Enter
   in the 115200-baud serial monitor.
2. Choose **Wi-Fi**, then **Scan and Add Network**, then the desired 2.4 GHz network.
   **Enter Network Manually** also supports a hidden SSID.
3. Enter the password with the on-screen keyboard. Up/Down/Left/Right move
   the highlight; A selects a character or action. Choose **abc**, **ABC**,
   or **#+=** to change pages. **Space**, **Backspace**, **Cancel** and **OK**
   are selectable buttons. No button combinations are required.
4. Passwords start **visible**, as requested. Hide/Show is optional. Choose
   **OK** to connect. A profile is remembered only after association and DHCP
   succeed. Watch Settings for the new address.

Up to **four** successful networks are remembered; the most recently successful
network is tried first at boot, followed by the others. Each attempt has a
12-second limit. A full list requires forgetting a network before adding a
different one. Saved Networks selects an existing profile; Forget a Network
asks for confirmation. Forgetting the current network opens the setup hotspot.
Games and saves are independent of network profiles.

## First setup and recovery

With no saved network, or after saved connection attempts fail, join
**GBA-Emulator**, password **gba-upload**, and open **http://192.168.4.1**.
Choose **Wi-Fi settings**. Scan/select a network or enter its name and visible
password, then choose **Connect and remember**. Rejoin your home Wi-Fi and use
the address shown on the console. The setup AP closes ten seconds after a
successful connection. Settings → Setup Hotspot opens recovery access without
forgetting stored profiles. A failed new connection preserves saved profiles
and returns to this hotspot.

If a page or save download stalls, return to the library and reset the ESP,
then refresh at its displayed address. A final hardware check observed an
intermittent transfer stall; reset recovered it, and the verified 619 KiB
snapshot downloaded in 1.55 seconds. Its cause has not been established.
Committed saves and remembered networks survive reset.

The serial alternative is `wifi add` + Enter, network name + Enter, then
password + Enter. Empty password means an open network; `!cancel` leaves the
wizard. Firmware does not echo serial credentials into logs. Other commands:
`wifi status`, `wifi scan`, `wifi setup`, `wifi connect N`, `wifi forget N`.
Numbers are one-based as printed by status; forget requires confirmation.
Use `press up/down/left/right/a/b` for the on-screen interface while unwired.

## Radio limits and performance tradeoffs

ESP32-S3 supports **2.4 GHz 802.11 b/g/n only**. It cannot join a 5 GHz-only
or 6 GHz-only network. A dual-band router can use the same name for both bands;
the ESP selects the 2.4 GHz radio. A phone on 5 GHz can reach it through the
same LAN, provided guest isolation or router policy does not block clients.
Current setup supports WPA2 Personal, compatible WPA2/WPA3 transition networks,
and open networks. Enterprise login, captive portals, WPA3-only networks and
64-digit raw hexadecimal PSKs are not implemented. SSIDs are 1–32 bytes and
passphrases are 8–63 printable ASCII characters (or empty for open networks).
The console keyboard covers printable ASCII; it cannot type Unicode SSIDs.

| Mode | Advantages | Disadvantages |
| --- | --- | --- |
| Home-network station (normal library) | Phone keeps internet; no manual network switch; uses router coverage | Needs a usable 2.4 GHz network; address may change; client isolation can block the browser |
| Console access point (setup/recovery) | Works without a router; fixed address; direct setup path | Phone must switch networks; may leave a network without internet; console supplies Wi-Fi coverage |
| AP + station (temporary setup transition) | Existing setup page remains reachable while joining | Shares one radio and channel; extra memory; AP clients may reconnect when the station changes channel |
| Radio off (gameplay) | Releases Wi-Fi resources and avoids uploads/flash changes during emulation | Browser controls/uploads/save downloads unavailable until returning to the library |

Station mode is a convenience and setup improvement; it does not by itself
increase emulator frame rate. Disabling Wi-Fi during games is the performance
choice. The existing SPI display still updates around seven to eight times per
second. Title/menu samples approached 60 emulated FPS; the tested active
Pole Position race measured 25.71 emulated / 6.78 LCD FPS while recycling
translation caches. See the agent handoff for the cache mitigation and limits.

## Saved files and implementation

Each saved game row offers **Save file**. It downloads a verified `.pgstate`
snapshot after Save State. Downloading does not modify device
progress. Loading on the ESP uses Options → Load State → Resume; file import
is not implemented. The export has a 32-byte little-endian header followed by
the snapshot: magic `PGST`, format version 1, ROM CRC32, ROM length, snapshot
schema, payload length, payload CRC32, reserved zero (eight uint32 fields).
The payload contains 416 KiB core state, 128 KiB cartridge RAM and a 75 KiB
240×160 RGB565 frame. It is tied to the current core/schema.

`wifi.c` manages event-driven connection/scan requests in the home task;
`wifi_profiles.c` validates the bounded NVS profile blob in namespace `pg_wifi`.
`wifi_settings.c` and `keyboard.c` implement the console flow; `wifi.html`
implements the embedded phone flow. Public status APIs never return saved
passwords. Credentials use ordinary NVS persistence, not encrypted credential
storage. Failed/uncertain NVS writes lock further profile mutations until
reset; firmware never erases NVS automatically. Network changes are rejected
during uploads or after a launch request.

Reference material reviewed for this design:

- [Espressif ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf): radio bands and capabilities.
- [ESP-IDF 5.5.6 Wi-Fi guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/api-guides/wifi.html): station/AP operation, shared channel and memory considerations.
- [Retro-Go keyboard/settings implementation](https://github.com/ducalex/retro-go/blob/master/components/retro-go/rg_gui.c): reference for lowercase/uppercase/symbol keyboard pages. PocketGBA uses its own drawing and selectable editing buttons.

See the [web API guide](README-web-ui.md), [emulator guide](README-emulator.md)
and [hardware pin guide](README-hardware.md) for the remaining interfaces.
