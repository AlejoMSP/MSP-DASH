# MSP-DASH

A digital gauge cluster for a turbocharged 2002 Mazda Miata (NB2) running rusEFI. Three round AMOLED screens show
gauges; one ESP32 "hub" reads the car (CAN bus and its own sensors) and sends everything to them over ESP-NOW.
A small OLED on the hub shows warning lamps and quick pages.

Power in the car (fuse, diode, TVS, buck options): docs/POWER.md.

## Quick start (Windows)

**Easiest:** download **MSP-DASH-Setup.exe** from the [latest release](https://github.com/AlejoMSP/MSP-DASH/releases/latest)
and run it. It asks what to install, which screens and gauge driver you have (saved, so the build scripts know them)
and your home WiFi, then sets everything up. It is not signed yet: Windows shows "Windows protected your PC" the first
time; click More info, then Run anyway.

**Or** paste this into any PowerShell window. It installs Git if needed, clones the repo into `C:\code\MSP-DASH` (or updates
it if it is already there), installs VS Code and puts its `code` command on PATH, and installs Arduino CLI, the ESP32
core and the libraries (inside the repo):

```
irm https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/main/install.ps1 | iex
```

Another folder, the board design and test tools too, or no VS Code (`-NoEditor`):

```
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/main/install.ps1))) -Path D:\projects -Hardware -Tests -NoEditor
```

Everything after that runs from your MSP-DASH folder (`cd C:\code\MSP-DASH`). `code .` opens it in VS Code; if `code`
is not found, close PowerShell and open a new one.


The stock tach and speedo: `aircore/` (ESP32 DevKitC + two DRV8833 at 5 V, aircore build 13, updated through the hub; set up on the hub's Stock gauges page). Pinout and calibration: aircore/README.md.

Current builds: **screens 257**, **hub 86**. Screens: the Waveshare AMOLED 1.43 (tested) and 1.75 (`.\tools\build-screens.ps1 -Board 1.75`, not yet tested on a real board).

![OLED pages](tools/icons/oled_pages_preview.png)

## Plans and open work

What is being worked on, waiting for a test or planned is in [Issues](https://github.com/AlejoMSP/MSP-DASH/issues):
labels `needs-test`, `hardware`, `software`, `docs`, `future`, `on-hold`. Tested something? Say so on its issue.

## What you need

The exact boards (which ESP32 for which job) and every part with a buy link: **[docs/HARDWARE.md](docs/HARDWARE.md)**.
*As an Amazon Associate I earn from qualifying purchases.*

## Hardware

| Board | Role | Address |
|---|---|---|
| ESP32 DevKitC (Freenove terminal board) | **Hub**: CAN, sensors, buttons, brightness, OLED, GPS, accelerometer, 433 MHz | DHCP |
| Waveshare ESP32-S3-Touch-AMOLED-1.43 (466x466) | **Left** screen | DHCP |
| same | **Center** screen (also logs to its SD card) | DHCP |
| same | **Right** screen | DHCP |

Every board gets its address from your router (DHCP). Each one shows it on its status overlay, and
`.\tools\find-boards.ps1` lists them all.

Hub peripherals: SN65HVD230 CAN transceiver, MAX31856 (EGT, hub 81; MAX6675 before), DHT22 (cabin temp/humidity), fuel level sender, GT-U7 GPS,
CC1101 433 MHz receiver (TPMS, in progress), 0.96" SSD1306 OLED, MPU6050 accelerometer, optional MCP23017 input
expanders, optional ADS1115 analog expanders, two page buttons, dash dimmer and lights-on inputs. Every GPIO with its terminal:
[docs/HUB_PINS.md](docs/HUB_PINS.md) (kept in step with `esp32-input/hub_pins.h` by a test).

## What it does

**Screens** (`esp32s3-amoled-bsp-base/`, LVGL 8 on Waveshare's BSP)
- Up to 8 named pages, each a 1-cell, 2-up, 3-up or 2x2 layout of needle, number, half-moon or trend-graph gauges, or
  a page of indicator lamps.
- Per gauge: signal, range, ticks, warning (flash or full-screen alert), peak hold, caption and value placement by
  coordinates, needle thickness and glow, 79 car icons (Material Design Icons) beside or instead of the caption.
- 10 contrast-checked colour schemes, switchable live from a button.
- Web editor with a live screen preview of each cell (caption, icon, sample value, colours), web dashboard,
  OTA updates.
- SD logging on the center screen, as MegaLogViewer binary (.mlg, the default) or CSV: start conditions (key on,
  RPM, speed, any sensor), log files named by the GPS date and time, a time column, button log markers.
- Clock gauge from the GPS time (12/24 hour).

**Hub** (`esp32-input/`)
- rusEFI over CAN (DBC-matched), ECU detection, 16 configurable custom CAN sensors (`/custom`).
- Own sensors: EGT, cabin temp/humidity, fuel level, GPS speed/time, accelerometer (lateral, accel/brake and vertical
  G, yaw rate), lamp inputs.
- Brightness from the car's lights and dimmer (or a knob), with day/night levels.
- Inputs and pins page: every GPIO and expander pin with what uses it; move any function to another GPIO; up to 16 inputs on free pins as buttons (active LOW or HIGH, press and hold actions), switches or analog sensors (pressure, voltage, temperature presets, or custom) feeding custom sensor slots; up to 16 outputs (relays, LEDs) switched by a signal, an input or a button.
- Two buttons, configurable on `/buttons`: press or hold 1/2/3/5/10 s, left/right/both. Actions: next/previous page,
  choose screen, go to page, dim/brighten, colour scheme, race mode, clear warning, log marker, show IPs, OLED next page.
- OLED warning panel (`/oled`): 8 lamps with icons, WARNING and DANGER levels, signal or wire-input triggers, plus
  pages (big number, values, G-meter, clock); a lit lamp takes the screen over.
- Bench simulator (`/simulator`) that drives every screen without the car.
- One web app at the hub's address, with a side menu: Dashboard (status tiles, warning panel, key readings), Setup (brightness, clock, accelerometer, I2C devices), Screens (each screen's own pages, picked Left / Center / Right), OLED, Live and custom sensors, Buttons, Logging, Firmware, Simulator, Raw CAN, 433 MHz.

## Game data

The hub can read sim-racing telemetry over Wi-Fi and show it on the gauges like any other signal, for bench testing
or sofa racing with no car connected. Turn it on from **Setup > Game data** (`/setup`): on/off, and the UDP port
(default 5300). The F1 games' own default port, 20777, is always listened on as well, so both ports are open at once.

Supported games:
- **Forza Motorsport 7 / Forza Horizon 4 / Forza Horizon 5 / Forza Motorsport (2023)** - Xbox: Settings > HUD and
  Gameplay > Data Out, turn it on, set the IP to the hub's address and the port to the one set on the Setup page.
- **F1 23 / F1 24 / F1 25** - Settings > Telemetry Settings, turn UDP Telemetry on, set the IP to the hub's address;
  the port can stay at its default, 20777.

Only recognized while the game is actually racing (not in a menu or replay); a format is told apart by its packet
size (Forza) or a header field (F1), never guessed. Filled in: RPM, speed, MAP (from Forza's boost gauge only),
throttle, brake (a flag, pedal over 5%), fuel level, coolant temp (from F1's engine temperature only), lateral/
accel-brake/vertical G (Forza only), the rev limiter flag, and a new **Gear** signal (N = 0, R = -1). If a real CAN
frame for a signal is also coming in, CAN wins; game data for a signal is dropped after 1 second of silence. The
Setup page's card shows which game is talking and how many packets per second.

Known gaps in this first pass: F1's fuel percentage and G-forces are not read (they are in different UDP packets
than the ones decoded here), so those two stay CAN/Forza-only for now.

## Getting started

New PC setup (arduino-cli, ESP32 core 3.3.11, libraries, `lv_conf.h`): [PREREQUISITES.md](PREREQUISITES.md).
Copy `esp32-input/wifi_config.h.example` to `wifi_config.h` (and the same for the screens) with your WiFi details.

### Flashing (PowerShell)

Hub (it builds with a few files from the screen folder, listed in `esp32-input/shared_files.txt`; the script copies
them in, builds, and with `-Upload` sends the result to the hub):

Run these from your MSP-DASH folder (the one with README.md, wherever you cloned it); the scripts check it and build
into `build\` inside the repo. No fixed addresses: the scripts find the boards with a broadcast search (`.\tools\find-boards.ps1` lists them), then ask the hub which screens are online
(`.\tools\build-screens.ps1 -List` shows them). The boards take their addresses from the router. `tools\boards.json` is
only for overriding (see `tools\boards.example.json`).

```powershell
cls
git pull origin main
.\tools\build-hub.ps1 -Upload
```

Updates over WiFi are refused while the engine runs or the car moves (`ota_guard.h`, hub 71 / screens 246 on); the
simulator's bench data does not count. From hub 72 / screens 247 they also need the update password: `OTA_PASSWORD` in
each board's `wifi_config.h` (the same on all of them; `""` = no password). `build-hub.ps1` reads it from the hub's
file and `build-screens.ps1` from the screens' file; type it on the hub's Firmware page.

Screens (all three):

```powershell
cls
git pull origin main
.\tools\build-screens.ps1 -Upload
```

One screen: `.\tools\build-screens.ps1 -Upload -Names Left`. Over USB: `.\tools\build-screens.ps1 -Port COM4`.

**Board info in the car:** press Next, Previous, Next, Previous on the page buttons within 3 s (or a button set to
"Board info" on the Buttons page). Every screen shows, for 15 s: its name, build, IP address, Wi-Fi network and
signal, uptime, role and whether it hears the hub, then the hub's and the gauge board's builds. A page button closes it.

Each screen listens to one hub only (screens 247 on): the first hub it hears after flashing, a factory reset, or Unpair
on its Settings page. After swapping the hub board, press Unpair on each screen.

Or build with the commands above and upload from the hub's Firmware page: the hub, and all screens from one file.
If a board stops answering over WiFi, flash it over USB (`build-screens.ps1 -Port COMx`; the hub: `arduino-cli upload -p COMx --fqbn <the fqbn in build-hub.ps1> --input-dir build\hub esp32-input`).

## Releases

[GitHub Releases](https://github.com/AlejoMSP/MSP-DASH/releases) are published by hand only, never on a push:
Actions > Release > Run workflow with "Publish" ticked (`.github/workflows/release.yml`, which runs
`tools/release-build.sh`). Each is named by the date (2026-12-07, then 2026-12-07.2), lists the commits since the
previous release with a full diff link (`tools/release-notes.py`), and has, per board:

| File | Use |
|---|---|
| `screens-waveshare-amoled-1.43.bin`, `screens-waveshare-amoled-1.75.bin`, `hub-esp32-devkitc.bin`, `aircore-*.bin` | update over WiFi (the hub's Firmware page or the build scripts) |
| the same names ending in `-full.bin` | first install over USB: bootloader, partitions and app in one file |
| `manifest.json` | board, firmware, build number, size and sha256 of every file |

**Logging any time, the debug log and the GPS lock dot (screens 257 / hub 86 on):** a screen with an SD card can log
whenever you want: **Log now** on its Logging page, a hub button set to "Logging on/off", or two taps on the top third of
the screen. The **debug log** (a separate CSV with every signal and the board's health, 10 rows a second) starts from
the same page, a hub button set to "Debug log on/off", or three taps on the bottom third. Neither survives a restart.
While logging, a LOGGING (or DEBUG LOG) pill shows on every page. "Only when I start it" is a start condition too.
The GPS sends its satellite count all the time (a "GPS Satellites" gauge shows it climbing) and a "GPS Lock" signal;
each screen can show a green lock dot at the top (Settings, Display).

**Touch and turning the picture (screens 254 on):** each screen's Settings page has a Touch card (off by default;
when on, tap, long press and four swipes each run one of the hub buttons' actions; page actions and Clear warning run
on that screen, the rest on the hub, hub 83 on) and a "Turn the picture" setting (0, 90, 180 or 270 degrees, at once).

**Updating from a release (hub 82 and screens 252 on):** at home, the hub and the screens check the latest release
once a day. The hub's Firmware page shows each board's build next to the latest one, with an Install button on any
board that is behind (each screen's own Update page has one too). Nothing installs until you click: the board
downloads its own file from GitHub, checks the size and sha256 against `manifest.json` and restarts. Not while the
engine runs, and with the update password if one is set. Never in the car (no internet there).

Release builds have no WiFi network or update password in them. Set the home network on the hub's Setup page (Hub
Wi-Fi, Home network) and on each screen's first-boot setup page; a network saved there wins over `wifi_config.h`. To flash a `-full.bin` over USB (Python with
`pip install esptool`; COM4 is your board's port):

```
cls
python -m esptool --port COM4 write_flash 0x0 hub-esp32-devkitc-full.bin
```

## Tests

Host tests run on a PC, no boards needed: [tests/host/README.md](tests/host/README.md). They cover the gauge config,
logging, simulator, button logic, GPS time, OLED panel and pages, accelerometer math, the CAN decoder, every web page's
script (in Node), a compile check of the whole hub sketch (`hub_typecheck.sh`) and of the screen sources
(`typecheck.sh`).

All of them in one go (Linux or WSL; ArduinoJson and LVGL are found in the repo's .arduino/libraries (setup-pc puts them there), or set
`ARDUINOJSON` / `LVGL`): `bash tests/host/run_all.sh`. GitHub Actions runs the same script on every push
(`.github/workflows/host-tests.yml`).

## Repository

| Path | What |
|---|---|
| `esp32s3-amoled-bsp-base/` | Screen firmware, plus the headers shared with the hub |
| `esp32-input/` | Hub firmware |
| `tests/host/` | Host tests and stubs |
| `tools/icons/` | Icon pipeline: Material Design Icons to LVGL fonts and 1-bit OLED bitmaps, previews |
| `tools/gen_fonts.sh` | Number fonts |
| `docs/` | Design notes, see below |

## Docs

| File | About |
|---|---|
| [CODE_GUIDE.md](docs/CODE_GUIDE.md) | How the code is organised, file by file |
| [HUB_PINS.md](docs/HUB_PINS.md) | Hub wiring, every GPIO with its terminal |
| [CAN-map.md](docs/CAN-map.md), [rusefi.dbc](docs/rusefi.dbc) | rusEFI CAN frames and decoding |
| [RUSEFI_LUA.md](docs/RUSEFI_LUA.md) | Lua script for EGT to rusEFI |
| [HUB_SPEED_SENSORS.md](docs/HUB_SPEED_SENSORS.md) | Hall speed sensor and GPS |
| [CONFIGURABLE_SENSORS.md](docs/CONFIGURABLE_SENSORS.md) | Custom CAN sensor slots |
| [HUB_433MHZ.md](docs/HUB_433MHZ.md) | CC1101 receiver and the TPMS decode work |
| [TODO.md](docs/TODO.md) | Tasks to be done, and the voltage divider values for 3.3 V inputs |
| [TIMELINE.md](docs/TIMELINE.md) | Build-by-build history |
| [esp32s3-amoled-board.md](docs/esp32s3-amoled-board.md) | Screen bring-up history and hardware findings |

## Status and next steps

Working on the bench: screens, hub, CAN from rusEFI, brightness, buttons, simulator, logging, OLED panel and pages, GPS,
accelerometer, the web app. Everything still open is in [docs/TODO.md](docs/TODO.md).

The old WROOM firmware was removed in build 149 and early bring-up sketches in build 114; both are in git history.

## License

MIT, see [LICENSE](LICENSE). Copyright (c) 2026 AlejoMSP. This covers the firmware, tools, hub board files and
enclosure. Anyone can use, change, share or sell it if they keep the copyright notice. A few files from other people
keep their own licenses; they are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

No warranty. This is a hobby project that sits in a car: you use it at your own risk.
