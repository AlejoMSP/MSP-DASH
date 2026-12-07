# Prerequisites

Setup steps for a new Windows machine to build/flash firmware in this
repo. Both firmwares (esp32s3-amoled-bsp-base screens, esp32-input hub) use
arduino-cli.

## Where to run the commands

Every command in this repo runs **from your MSP-DASH folder** (the one with README.md), on your own PC, wherever you
cloned it. Open PowerShell there first:

```powershell
cd <your MSP-DASH folder>
```

The scripts in `tools\` check this and tell you the `cd` line if you are somewhere else.

## One-time environment setup

**Easiest:** the one-line installer in the README (Quick start) clones the repo into `C:\code\MSP-DASH` and runs the
setup below for you. If you already have the repo:

**One script does it all:** `tools\setup-pc.ps1` installs Git, Arduino CLI and the ESP32 core 3.3.11, and puts the
pinned libraries (lvgl 8.4.0, ArduinoJson 7.2.0, GFX Library for Arduino 1.6.9, ESP Async WebServer 3.12.1, Async TCP 3.6.1) and the
project's `lv_conf.h` **inside the repo**, in `.arduino\libraries` (git-ignored). The builds use only that folder, so
every PC builds with exactly these versions, and your other Arduino projects and your `Documents\Arduino\libraries`
are left alone. `-Hardware` adds KiCad, Python and Java; `-Tests` adds WSL Ubuntu with g++ and Node; `-Esp8266` the
ESP8266 core.

From your MSP-DASH folder:

```powershell
cls
git pull origin main
powershell -ExecutionPolicy Bypass -File tools\setup-pc.ps1 -Hardware -Tests
```

It needs **winget** (built into Windows 10/11; if it is missing, the script says how to get "App Installer" from the
Microsoft Store). If it stops with "arduino-cli is installed but not on PATH yet", close PowerShell, open a new one in
your MSP-DASH folder and run it again.

Run it again after a `git pull` that changes the library versions; it skips what is already there.

## Board-specific compile flags

The ESP32-S3 AMOLED board (esp32s3-amoled-bsp-base) needs board
options beyond the default profile - its default has PSRAM disabled and
flash set to 4MB, both wrong for this board's actual ESP32-S3R8 chip
(8MB PSRAM) and 16MB flash:

Every build goes through the scripts in `tools\`, run from your MSP-DASH folder. They build into `build\` inside the
repo (git-ignored) with the libraries in `.arduino\libraries`, so the repo can live anywhere on your PC:

```powershell
cls
git pull origin main
.\tools\build-screens.ps1 -Upload        # every screen the hub lists as online; -Names Left for one; -Port COM4 for USB
.\tools\build-hub.ps1 -Upload            # hub over Wi-Fi (found as msp-dash-hub.local)
.\tools\build-aircore.ps1 -Port COM6     # gauge board over USB
```

Each Wi-Fi upload line should end in `HTTP 200`; the board then reboots (the build number shows on its web page).
Use `curl.exe`, not `curl`, if you type an upload by hand: in Windows PowerShell `curl` is a different command.

### USB serial commands

`arduino-cli monitor -p COMx -c baudrate=115200`, then type a command and press Enter (typing is not echoed):

| Command | What it does |
|---|---|
| `info` | name, build, role, IP (static or DHCP), MAC |
| `ip <ip> <gateway> <mask> [dns]` | static IP, saved, reboots |
| `dhcp` | back to DHCP, reboots |
| `role main` / `role remote` | ESP-NOW role, saved, reboots |
| `name <text>` | board name (up to 20 characters), no reboot |

The same settings over WiFi: `/net?ip=&gw=&mask=`, `/net?dhcp=1`, `/role?set=remote`, `/name?set=Remote%201`.

`--build-path` on compile and `--input-dir` on upload must name the same folder, or upload sends an old binary
(this once looked like an OTA firmware bug). `CDCOnBoot=cdc` puts Serial on the USB port. The partition scheme is
explained below.

## IMPORTANT: partition scheme required

This board's default partition scheme is sized for 4MB flash chips,
NOT this board's actual 16MB - even with FlashSize=16M set, the app
partition stayed tiny (~1.25MB), which we discovered the hard way once
the sketch grew past that ceiling (103% overflow). Compile and upload
commands for esp32s3-amoled-bsp-base MUST include
PartitionScheme=app3M_fat9M_16MB (a real 16MB-sized scheme, 3MB app
partition) or the build will fail once the sketch grows large enough:

By hand (the build script does this for you), from your MSP-DASH folder:

```powershell
$env:ARDUINO_DIRECTORIES_USER = "$PWD\.arduino"
arduino-cli compile --clean --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB esp32s3-amoled-bsp-base
arduino-cli upload -p COMx --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB esp32s3-amoled-bsp-base
```

## Input board (esp32-input)

Hub (ESP32 DevKitC; the router gives its address, the scripts find it as msp-dash-hub.local). Copy `esp32-input/wifi_config.h.example` to `wifi_config.h` and fill in the same
network as the screens. First flash over USB, then over WiFi:

From your MSP-DASH folder:

```powershell
cls
git pull origin main
.\tools\build-hub.ps1 -Upload
```

`build-hub.ps1` copies the shared files (`esp32-input/shared_files.txt`), builds into `build\hub` and uploads over Wi-Fi.
First flash over USB: `.\tools\build-hub.ps1`, then
`arduino-cli upload -p COM6 --fqbn esp32:esp32:esp32:FlashFreq=40,FlashMode=dio,PartitionScheme=min_spiffs --input-dir build\hub esp32-input`.

The input board is also the hub: it reads CAN (SN65HVD230 on GPIO 21 TX, 22 RX) and sends the data to every screen, so all three screens are set to role remote. The copy line brings in the screens' CAN decoder, so there is one copy in the repo.
