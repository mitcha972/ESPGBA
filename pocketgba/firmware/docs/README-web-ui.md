# PocketGBA web UI — how it works and where to make changes

Open this library manager on the same LAN as the console, using the address
shown in LCD Settings. First setup/recovery uses **http://192.168.4.1** on the
console's setup Wi-Fi network. See the
[Wi-Fi setup guide](README-wifi.md) for changing networks and keyboard controls. The ESP32 serves the page locally; it does
not require internet hosting. Games execute on the ESP32, while the page lists,
uploads, launches, deletes games, and downloads saved-state files.

All code paths below are relative to **`pocketgba/firmware/`** unless a link
points elsewhere. See the [user guide](../../../README.md) for setup and
the [emulator guide](README-emulator.md) for the console itself.

## Files to know

| File | Responsibility |
| --- | --- |
| [`main/index.html`](../main/index.html) | All page markup, inline CSS, and browser JavaScript |
| [`main/web_server.c`](../main/web_server.c) | Serves the page and implements the HTTP API |
| [`main/rom.c`](../main/rom.c), [`rom.h`](../main/rom.h) | Game directory, free space, upload validation, deletion, and flash access |
| [`main/wifi.c`](../main/wifi.c) | Remembered station connections, scans and fallback setup AP |
| [`main/config.h`](../main/config.h) | Wi-Fi credentials, upload chunk size, and filename buffer length |
| [`main/home.c`](../main/home.c) | Refreshes the LCD library after a web upload/delete |
| [`main/CMakeLists.txt`](../main/CMakeLists.txt) | Embeds `index.html` and `wifi.html` with `EMBED_TXTFILES` |
| [`tests/web_ui_test.cjs`](../tests/web_ui_test.cjs) | Browser-logic checks using a mock DOM and mock requests |

There is no npm build, framework, or separate web deployment. Editing HTML is
a firmware source change: **rebuild and flash the firmware** to serve the new
version from the ESP32. Refreshing a phone page alone cannot update the binary.

## Request and upload flow

```mermaid
flowchart LR
    Browser[Phone browser] -->|GET /| Page[Embedded index.html]
    Page -->|GET /api/rom| API[web_server.c]
    Page -->|POST or DELETE /api/rom| API
    API --> Storage[rom.c: flash and NVS directory]
    API -->|Task notification| Home[home.c: redraw console library]
```

On page load, `refresh()` fetches storage and game information. Selecting a
file calls `selectionError()` and `controls()` to check its name, slot count,
and aligned storage requirement. Upload sends the **raw file bytes** using
`XMLHttpRequest`, allowing upload-progress events.

Firmware reserves an unused extent, writes bounded chunks, checks the GBA
header/checksum and flash-readback CRC, and commits the library directory.
Only then is the game published. A 100% browser progress bar means transmission
finished, not that the firmware has committed the game.

After an upload or delete, the browser refreshes the library and the server
notifies the LCD home task. Neither action launches a game. The web server
and Wi-Fi are used in home mode; gameplay is a separate boot mode with Wi-Fi off.

## Browser code map

Inside [`index.html`](../main/index.html):

| Part | What to change there |
| --- | --- |
| `<style>` and `:root` | Theme, spacing, typography, and responsive layout |
| `.topbar`, `.hero`, `.howto` markup | Branding, heading, and instructions |
| `.workspace`, `.game-card`, `.upload-card` | Main library/upload arrangement |
| `mib()` / `reserved()` | Display units and sector-rounded size calculation |
| `selectionError()` | Browser-side filename, slot, and capacity checks |
| `controls()` | Disabled states, selected-file labels, and size meter |
| `refresh()` | Fetch/validate status JSON and render game rows |
| `removeGame()` | Confirmation, DELETE request, and refresh |
| Upload click handler | POST headers/body, progress, timeout, and completion |
| `say()` / `unavailable()` | Feedback text and disconnected-state handling |

JavaScript looks up elements by IDs including `rom`, `upload`, `library`,
`message`, `connection`, `progress`, and `refresh`. Preserve those IDs when
changing layout, or update their lookups and tests together. The browser tests
also extract the current inline `<script>` block; splitting scripts requires
updating that test harness.

## HTTP API

| Request | Input | Response/behavior |
| --- | --- | --- |
| `GET /` | None | Embedded HTML, `Cache-Control: no-store` |
| `GET /api/rom` | None | JSON library and storage status |
| `POST /api/rom` | Raw `.gba` body; `Content-Type: application/octet-stream`; `X-ROM-Name: encodeURIComponent(filename)` | Validate, write, verify, and commit a game; return confirmation text |
| `DELETE /api/rom` | Empty body; `X-ROM-ID` containing a valid decimal game ID | Remove that directory entry and free its game-storage extent |
| `POST /api/play` | Empty body; decimal `X-ROM-ID` | Queue a verified one-shot game boot, then stop Wi-Fi |
| `GET /api/save?id=N` | Decimal game ID | Download verified snapshot or 404 when absent |
| `GET /wifi` | None | Embedded network setup page; password visible by default |
| `GET /api/wifi` | None | Connection/IP, saved SSID names and scan results; no passwords |
| `POST /api/wifi` | Small `application/json` body | Queue `scan`, `setup`, `connect` (ssid/password), `saved` or `forget` (one-based index) |

**Play** sends an explicit launch request; uploading alone never launches.
The handler sends its response before home stops HTTP/Wi-Fi and reboots.
**Save file** appears only when a snapshot exists; it verifies the stored
payload CRC before exporting a `.pgstate`. See the Wi-Fi guide for the format.
File import is not implemented.

Example status response, with one 4 MiB game:

```json
{
  "games": [{"id": 1, "name": "Example.gba", "size": 4194304, "has_state": false}],
  "capacity": 8388608,
  "used": 4194304,
  "free": 4194304,
  "largest_free": 4194304,
  "block_size": 4096,
  "max_games": 16,
  "uploading": false,
  "locked": false
}
```

Sizes are **bytes**. Each game's `size` is its exact file length; `used`
includes whole flash sectors. Upload fit depends on `largest_free`, which can
be smaller than `free` after deletions. The browser rounds the file length up
to `block_size` before comparing it.

Common errors are 400 for invalid input/header checks, 408 for timeout, 409 for
busy/locked storage or duplicate names, 413 for a body larger than the ROM
partition, 415 for the wrong content type, and 507 for insufficient contiguous
space or slots. Deleting a missing game can return 404. Flash or metadata
failures can return 500. The response body contains the user-facing explanation.
The server's whole-upload deadline is five minutes; the browser XHR timeout is
ten minutes, and server socket receive/send timeouts are five seconds.

## Recipes for specific changes

### Change colors, copy, or mobile layout

1. Edit `main/index.html`. Theme variables are `--ink`, `--muted`, `--purple`,
   `--line`, `--lime`, and `--red`; page background is also set in `:root`.
2. Change the appropriate markup or selector. The compact layout uses
   `@media(max-width:660px)`; reduced-motion styling has its own media query.
3. Keep the controls' IDs and accessible labels/status regions connected.
4. Run the web tests, then rebuild/flash and inspect phone and desktop widths.

These styles affect the phone page. Console LCD colors are drawn separately
in `home.c` and `emulator.c`, as explained in the emulator guide.

### Change networks or setup-hotspot defaults

Use Settings or the `/wifi` page for home-network credentials; no rebuild
is required. Only the fallback hotspot defaults use `APP_WIFI_SSID` and
`APP_WIFI_PASSWORD` in `config.h`. See the [Wi-Fi guide](README-wifi.md).

### Add a field to each game row

1. Check whether `rom_info_t` / `rom_get_library()` already provide the data.
2. Add the JSON field in `status_handler()` in `main/web_server.c`.
3. Read/render it in `refresh()` in `main/index.html`.
4. Update mock responses and assertions in `tests/web_ui_test.cjs`.

Keep filename rendering through `textContent`, as the current code does.
Browser display changes should not require a storage-directory format change.

### Change upload rules or storage limits

Browser checks in `selectionError()` provide early feedback; authoritative
checks live in `upload_handler()` and `rom.c`. Update both sides and their
tests when changing accepted names, lengths, or formats. Current filenames
allow up to 95 UTF-8 bytes, reject separators/control characters and `._`
metadata prefixes, and require `.gba`.

Capacity comes from the real `rom` partition; slot count comes from
`ROM_MAX_GAMES` in `rom.h`. Editing a label in HTML cannot increase storage.
Increasing slots changes the persisted directory structure; moving partition
boundaries affects existing device data. See the emulator guide before either change.

### Split CSS/JavaScript into separate files or add an endpoint

The server currently registers nine method/URI handlers. A new
`<link href="style.css">` or `<script src="app.js">` also needs firmware
embedding and an HTTP route serving that asset with its content type.
Update `main/CMakeLists.txt`, `web_server_start()` and its handler capacity,
then adapt the browser tests' inline-script extraction. Keep simple visual
edits in the existing file unless a split solves a specific maintenance problem.

## Check a change

From the app folder:

```powershell
node --test tests/web_ui_test.cjs tests/wifi_ui_test.cjs
idf.py build
idf.py -p COM9 flash monitor
```

The 15 browser tests cover network setup, visible password defaults, explicit
Play/save-file links, and fit/rounding, invalid and duplicate files,
filename rendering, uploads, deletion confirmation, and busy/unavailable-storage
states. They use a mock DOM; they do **not** render CSS or contact a board.
Storage changes also need the `rom` suite described in the emulator guide.

Opening `main/index.html` directly in a desktop browser is useful for a rough
layout preview, but `/api/rom` is unavailable there. Full interaction requires
the ESP32 server or a mock server implementing the same API. Firmware also
sends `no-store` headers, so normal reloads request the page/status again.

