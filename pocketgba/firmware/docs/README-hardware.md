# PocketGBA wiring and controls

All numbers below are **GPIO labels**, not header positions. This plan assumes
an ESP32-S3 development board with an N16R8
module and the listed GPIOs exposed. N16R8 specifies memory, not the carrier
board's regulator or power circuit; check the actual board before power wiring.
The existing ILI9488 LCD connections are preserved.

## Controls implemented in firmware

The NOYITO switch module is digital, not an analog joystick. Connect **COM
to GND**. Each independent momentary button connects its assigned GPIO to
GND when pressed. Do not connect any control to 5 V. Firmware enables
internal 3.3 V pull-ups and requires 20 ms of stable contact for both edges.
On four-leg tactile buttons, use the two contacts that are disconnected
until pressed; the two legs on one side may already be joined internally.

| Physical connection | ESP32 GPIO | Gameplay function |
| --- | ---: | --- |
| Joystick UP | 4 | GBA Up |
| Joystick DOWN / DWN | 5 | GBA Down |
| Joystick LEFT / LFT / LET | 6 | GBA Left |
| Joystick RIGHT / RHT | 7 | GBA Right |
| Joystick CENTER / MID | 15 | Open/resume emulator Options |
| Joystick COM | GND | Common for the joystick switches |
| Joystick SET | Unconnected | Spare switch |
| Joystick RST | Unconnected | Spare switch; **not** ESP32 EN/reset |
| A button | 16 | GBA A |
| B button | 17 | GBA B |
| C button | 18 | GBA L |
| D button | 21 | GBA R |
| Start button | 1 | GBA Start |
| Select button | 2 | GBA Select |
| Other contact of all six buttons | GND | Common return |

There are no button combinations or Turbo A assignments. Buttons remain
pressed in the game for as long as their switches are held. Diagonals and
direction + action combinations work; opposite directions on the same axis
are neutralized. Inputs held during boot or across pause/resume must first
be released, preventing a launch button from also pressing Start in-game.

| Screen | Controls |
| --- | --- |
| Library | Up/Down move one entry per press; A or Start launches |
| Gameplay | All ten GBA buttons; Center opens Options |
| Options | Up/Down move; A or Start activates; B goes back/resumes; Center resumes |
| Delete-state confirmation | Release then press A/Start again to confirm; B or Up/Down cancels |

Serial commands continue to work. `press up/down/left/right/a/b/c/d/start/select`
taps a gameplay button for eight emulated frames (enter one name, not the
slashes). `press l` and `press r` remain aliases for C and D.
`press options` / `press center` opens or resumes Options. In menus,
`press up`, `press down`, `press a`, `press start`, and `press b` act like
their physical controls. The existing `menu`, `resume`, save/load, W/S,
ANSI Up/Down, and Enter commands remain available.
During gameplay, `keys` prints the active-low GBA KEYINPUT register and
current serial/physical libretro masks. Send `press a` and then `keys`
promptly (or queue both lines) to inspect the eight-frame tap; after release
the GBA register is `03ff` and both frontend masks are `0000`.

## LCD, touch, SD and amplifier allocation

Only the LCD and controls currently have working drivers. Touch, SD and I2S
pins are **reserved** in `main/config.h`; assigning pins does not implement
touch calibration, SD ROM loading, or audio playback. Audio is still drained
and discarded. The game library still uses internal flash.

| Device pin | ESP32 connection | Status |
| --- | --- | --- |
| TFT CS | GPIO10 | Existing LCD |
| TFT RESET / RST | GPIO9 | Existing LCD |
| TFT DC / RS | GPIO8 | Existing LCD |
| TFT SDI / MOSI | GPIO11 | Existing SPI2 MOSI |
| TFT SCK / CLK | GPIO12 | Existing SPI2 SCLK |
| TFT SDO / MISO | **Unconnected** | Avoid contention on the shared read line |
| Touch T_DIN | GPIO11 | Shared SPI MOSI; reserved |
| Touch T_CLK | GPIO12 | Shared SPI SCLK; reserved |
| Touch T_DO | GPIO13 | Shared SPI MISO; reserved |
| Touch T_CS | GPIO14 | Reserved; firmware holds HIGH |
| Touch T_IRQ | GPIO39 | Reserved; not sampled |
| SD MOSI / DI / CMD | GPIO11 | Shared SPI MOSI; reserved |
| SD SCK / CLK | GPIO12 | Shared SPI SCLK; reserved |
| SD MISO / DO / DAT0 | GPIO13 | Shared SPI MISO; reserved |
| SD CS / DAT3 | GPIO40 | Reserved; firmware holds HIGH |
| MAX98357A BCLK | GPIO41 | Reserved |
| MAX98357A LRC / LRCLK / WS | GPIO42 | Reserved |
| MAX98357A DIN | GPIO47 | Reserved |
| MAX98357A GAIN | Leave open initially | Check the actual breakout; default gain |
| MAX98357A SD / SD_MODE | GND while audio is unimplemented | Hardware shutdown; revisit for audio driver |
| Every peripheral GND | Common system GND | Required |

Add 10 kOhm pull-ups from touch CS and SD CS to **3.3 V** so they remain
deselected during reset as well as after firmware starts. Do not connect the
TFT's SDO to GPIO13: the ILI9488 read output can fail to release the bus when
deselected. Touch T_DO is a different pin. A separate SD module must release
MISO when its CS is HIGH; some buffered modules need modification or a
different bus. Future SD startup must put the card into SPI mode with other
devices deselected before ordinary shared-bus traffic. Use IDF bus arbitration
and each device's own SPI speed; the LCD's 40 MHz is not a touch clock.

GPIO0/3/45/46 are left free as strapping pins; 19/20 stay free for native USB,
43/44 for the UART console, and 35/36/37 for N16R8 octal PSRAM. GPIO38 and
48 are unused because development-board RGB LED wiring varies. GPIO39-42
are allocated here as general I/O, so external four-wire JTAG cannot use them.

## Power connections: identification still required

This wiring guide describes the proof-of-concept plan. Verify the exact board
and module labels before connecting power; this is not a finalized schematic.

| Component | Power allocation / prerequisite |
| --- | --- |
| LiPo | One 3.7 V nominal, 4.2 V full-charge cell; verify polarity, protection, capacity and permitted charge current |
| TP4056 B+ / B- | Battery terminals; B+ to cell positive, B- to cell negative **after** verifying the module and cell ratings |
| TP4056 USB-C input | Charger supply input; no ESP32 GPIO needed |
| TP4056 OUT+ / OUT- | Use protected output for the system **only if these terminals and protection are actually present**; B+/B- alone does not establish protection |
| MT3608 input | Protected battery supply through a power switch; verify IN+/IN- labels and low-voltage protection first |
| MT3608 OUT+ / OUT- | Adjust and measure **5.0 V before connecting any electronics**; OUT- is the system ground after any protection circuit |
| ESP32 development board | Regulated 5 V to its documented 5V/VIN input, only after carrier-board identification; never 5 V to 3V3 or a GPIO |
| Bare ESP32-S3 module | Requires regulated 3.3 V and a proper carrier circuit; the development-board 5 V connection does not apply |
| TFT VCC and LED/backlight | Verify this HOSYOND board's regulator/backlight ratings before choosing 5 V or 3.3 V; LED is not an ESP32 GPIO load |
| SD VCC | **Pending identification**: a bare 3.3 V breakout differs from a regulated 5 V module; all ESP32-side signals must be 3.3 V compatible |
| MAX98357A VIN | Planned regulated 5 V; check supply current and local decoupling for the chosen speaker |
| Speaker | Add a suitable 4 or 8 ohm speaker across amplifier SPK+ and SPK-; neither speaker terminal goes to GND |

If the charger has no protected output, use a properly protected cell or a
separate suitable protection circuit; do not bypass its negative-side
protection by tying battery B- directly to system OUT-. Battery protection
and charging load sharing are different functions. Set TP4056 charge current
to the cell manufacturer's allowed value; do not assume a module's common
1 A setting suits an unknown LiPo. Keep the console load switched off while
charging with an ordinary TP4056, or add a proper power-path/load-sharing
circuit. Disconnect the external 5 V boost supply before plugging USB into
the ESP32 unless the actual board has a verified power-selection circuit.
The MT3608's advertised switch-current rating is not its guaranteed 5 V
output current; budget the LCD, ESP32 radio and amplifier together.

Needed to finalize power: photos/model numbers of the ESP32 carrier, both
sides of the TP4056 and SD boards, the boost input labels, and the LiPo's
capacity/charge specification. Touch/SD/amplifier power-up remains a separate
hardware-validation step.

## Sources and hardware verification

- [Espressif DevKitC-1 guide](https://docs.espressif.com/projects/esp-idf/en/v4.4.3/esp32s3/hw-reference/esp32s3/user-guide-devkitc-1.html): GPIO labels, USB/UART, power-input choices.
- [Espressif current development-kit guide](https://documentation.espressif.com/espressif-esp-dev-kits/en/latest/esp32s3/esp-dev-kits-en-master-esp32s3.pdf): octal-memory restrictions and board revisions.
- [NOYITO module pin descriptions](https://tiendamia.com.uy/p/amz/b07k5pfpnc/noyito-modulo-de-boton-de-cinco-direcciones-de-5-canales) and [equivalent 8-pin switch manual](https://joy-it.net/files/files/Produkte/COM-5WS/COM-5WS_Manual-EN_2025-08-25.pdf): common and independent switches; verify by continuity before wiring.
- [ILI9488 shared-SPI caveat](https://github.com/Bodmer/TFT_eSPI/discussions/898): leave TFT SDO disconnected.
- [MAX98357A breakout pin guide](https://learn.adafruit.com/adafruit-max98357-i2s-class-d-mono-amp/pinouts): power, three I2S signals, shutdown and bridge-tied speaker output; compare against the actual breakout.
- [TP4056 power-sharing discussion](https://forum.arduino.cc/t/tp4056-lithium-charger-module-modification-to-add-power-sharing/1008473): additional load-sharing circuitry is needed.

Offline button tests cover mapping, bounce, holds, menu transition suppression,
boot-held buttons, aliases and direction combinations. They cannot validate
actual module pin order, voltages, SPI electrical behavior or switch timing
on the board. Before flashing, verify wiring with power removed; then test
library navigation, each game's buttons, center pause/resume and a fresh
press for delete confirmation.

