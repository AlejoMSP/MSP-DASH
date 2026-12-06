# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# setup-pc.ps1 - installs everything this project needs on a Windows PC. Safe to run again: it skips what is there.
#   powershell -ExecutionPolicy Bypass -File tools\setup-pc.ps1                 boards (git, arduino-cli, ESP32 core, libraries)
#   ... -File tools\setup-pc.ps1 -Hardware                                      + KiCad, Python, Java (board design, Freerouting)
#   ... -File tools\setup-pc.ps1 -Tests                                         + WSL Ubuntu with g++ and Node (tests/host/run_all.sh)
#   ... -File tools\setup-pc.ps1 -Esp8266                                       + the ESP8266 core (old Wemos D1 Mini gauge board only)
param([switch]$Hardware, [switch]$Tests, [switch]$Esp8266)
$ErrorActionPreference = "Continue"
$repo = Split-Path $PSScriptRoot -Parent
function Step($t) { Write-Host ""; Write-Host "== $t" -ForegroundColor Cyan }
function RefreshPath { $env:Path = [Environment]::GetEnvironmentVariable("Path", "Machine") + ";" + [Environment]::GetEnvironmentVariable("Path", "User") }
function WingetInstall($id, $name) {
  $have = winget list --id $id --exact --accept-source-agreements 2>$null | Select-String $id
  if ($have) { Write-Host "$name already installed" } else {
    Write-Host "Installing $name ..."
    winget install --id $id --exact --silent --accept-package-agreements --accept-source-agreements
  }
}

Step "winget"
if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
  Write-Host "winget is missing: install 'App Installer' from the Microsoft Store, then run this again." -ForegroundColor Red; exit 1
}

Step "Programs"
WingetInstall "Git.Git" "Git"
WingetInstall "ArduinoSA.CLI" "Arduino CLI"
if ($Hardware) {
  WingetInstall "KiCad.KiCad" "KiCad"
  WingetInstall "Python.Python.3.12" "Python 3.12"
  WingetInstall "EclipseAdoptium.Temurin.21.JRE" "Java 21 (for Freerouting)"
}
RefreshPath
if (-not (Get-Command arduino-cli -ErrorAction SilentlyContinue)) {
  Write-Host "arduino-cli is installed but not on PATH yet: close PowerShell, open a new one, run this again." -ForegroundColor Yellow; exit 1
}
arduino-cli version

Step "Arduino CLI: boards"
if (-not (Test-Path "$env:LOCALAPPDATA\Arduino15\arduino-cli.yaml")) { arduino-cli config init }
if ($Esp8266) { arduino-cli config add board_manager.additional_urls https://arduino.esp8266.com/stable/package_esp8266com_index.json }
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.11          # pinned: the version the project is built and tested with
if ($Esp8266) { arduino-cli core install esp8266:esp8266 }

Step "Arduino update index (before installing libraries)"
arduino-cli lib update-index

Step "Arduino CLI: libraries (pinned versions)"
arduino-cli lib install "lvgl@8.4.0"                  # 8.4, not 9: the screen code is written for LVGL 8
arduino-cli lib install "ArduinoJson@7.2.0"
arduino-cli lib install "GFX Library for Arduino@1.6.9"
arduino-cli lib install "ESP Async WebServer@3.12.1"  # pulls in Async TCP

Step "lv_conf.h (the project's copy)"
$user = (arduino-cli config get directories.user 2>$null | Where-Object { $_.Trim() -ne "" } | Select-Object -First 1)
if (-not $user) { $user = Join-Path ([Environment]::GetFolderPath("MyDocuments")) "Arduino" }   # Documents, wherever Windows keeps it
$libs = Join-Path $user "libraries"
Copy-Item (Join-Path $repo "lvgl-config\lv_conf.h") (Join-Path $libs "lv_conf.h") -Force
Write-Host "copied to $libs\lv_conf.h"
$extra = Get-ChildItem $libs -Directory | Where-Object { $_.Name -like "lvgl*" -and $_.Name -ne "lvgl" }
if ($extra) {   # a second LVGL (old backup, v9) makes the compiler pick the wrong one
  $dest = Join-Path $user "lvgl-moved-out"; New-Item -ItemType Directory -Force $dest | Out-Null
  foreach ($d in $extra) { Move-Item $d.FullName $dest -Force; Write-Host "moved $($d.Name) out of libraries (to $dest)" -ForegroundColor Yellow }
}

Step "lvgl demos and examples"
$lvgl = "$env:USERPROFILE\OneDrive\Documents\Arduino\libraries\lvgl"
Copy-Item -Path "$lvgl\demos" -Destination "$lvgl\src\demos" -Recurse -Force
Copy-Item -Path "$lvgl\examples" -Destination "$lvgl\src\examples" -Recurse -Force

Step "Git settings for this repo (safe in synced folders such as OneDrive)"
git -C $repo config windows.appendAtomically false
git -C $repo config gc.auto 0
git -C $repo config core.autocrlf true

if ($Tests) {
  Step "WSL Ubuntu with g++ and Node (for tests/host/run_all.sh)"
  if (-not (wsl -l -q 2>$null | Select-String "Ubuntu")) {
    Write-Host "Installing WSL Ubuntu: Windows may ask to restart. After the restart, open Ubuntu once to set a user, then run this again with -Tests." -ForegroundColor Yellow
    wsl --install -d Ubuntu
  } else {
    wsl -d Ubuntu -- bash -c "sudo apt-get update -qq && sudo apt-get install -y -qq g++ gcc nodejs git unzip"
    $wslRepo = (wsl -d Ubuntu -- wslpath -a ($repo -replace '\\', '/')).Trim()
    Write-Host "Run the tests:  wsl -d Ubuntu -- bash -c 'cd $wslRepo/tests/host && bash run_all.sh'   (run_all.sh finds ArduinoJson in your Arduino libraries)"
  }
}

Step "Check"
arduino-cli core list
arduino-cli lib list
Write-Host ""
Write-Host "Done. Build the hub with:  .\tools\build-hub.ps1   (screens: see PREREQUISITES.md)" -ForegroundColor Green
Write-Host "Done. Build the screen with:  .\tools\build-screen.ps1   (screens: see PREREQUISITES.md)" -ForegroundColor Green
