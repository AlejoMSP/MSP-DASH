# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Builds the stock gauge board firmware (aircore, ESP32 DevKitC) and uploads it over USB.
# Run from your MSP-DASH folder (the one with README.md). The build goes to build\aircore in the repo.
#   .\tools\build-aircore.ps1 -Port COM6            build and upload
#   .\tools\build-aircore.ps1 -S3 -Port COM7        the ESP32-S3 Super Mini on the carrier board (rev C); -S3 -Upload over the air
#   .\tools\build-aircore.ps1 -Zero -Port COM7      the Waveshare ESP32-S3-Zero (GPIO 3-10); first flash: hold BOOT, then plug in
#   .\tools\build-aircore.ps1 -Port COM6 -Monitor   then open the serial monitor
#   .\tools\build-aircore.ps1 -Upload             build and send it through the hub (aircore 13 or later on the board, hub 77)
#   .\tools\build-aircore.ps1                       build only
param([string]$Port = "", [switch]$Monitor, [switch]$Upload, [string]$Mac = "", [switch]$S3, [switch]$Zero)
. (Join-Path $PSScriptRoot "repo.ps1"); Assert-RepoLibraries
if (-not $S3 -and -not $Zero) {   # not typed: this PC's hardware list (MSP-DASH-Setup)
  $hw = Get-LocalHardware
  if ($hw -and $hw.gauge -eq "s3") { $S3 = $true; Write-Host "Gauge driver from your hardware list: ESP32-S3 Super Mini" }
  elseif ($hw -and $hw.gauge -eq "zero") { $Zero = $true; Write-Host "Gauge driver from your hardware list: Waveshare ESP32-S3-Zero" }
}
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$sketch = Join-Path $root "aircore"
$build = Join-Path $root "build\aircore"
$fqbn = "esp32:esp32:esp32"                                  # ESP32 DevKitC (the bench gauge board)
if ($S3) { $fqbn = "esp32:esp32:esp32s3:CDCOnBoot=cdc"; $build = Join-Path $root "build\aircore-s3" }   # ESP32-S3 Super Mini on the carrier board rev C
$props = @()
if ($Zero) {   # Waveshare ESP32-S3-Zero: same chip, its own pins, RGB LED and BOOT button (aircore 15 on)
  $fqbn = "esp32:esp32:esp32s3:CDCOnBoot=cdc"; $build = Join-Path $root "build\aircore-zero"
  $props = @("--build-property", "compiler.cpp.extra_flags=-DAC_BOARD_ZERO", "--build-property", "compiler.c.extra_flags=-DAC_BOARD_ZERO")
}
Invoke-ArduinoCompile (@("--clean", "--fqbn", $fqbn) + $props + @("--build-path", $build, $sketch))
if ($LASTEXITCODE -ne 0) { Write-Host "Build FAILED" -ForegroundColor Red; exit 1 }
if ($Upload) {   # over the air: the hub passes it on over ESP-NOW (1 to 2 minutes, engine off)
  . (Join-Path $PSScriptRoot "boards.ps1")
  $hub = Get-HubAddress
  $pw = ""
  $cfg = Join-Path $root "esp32-input\wifi_config.h"   # the hub's update password
  if (Test-Path $cfg) { $m = Select-String -Path $cfg -Pattern '^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"' | Select-Object -First 1; if ($m) { $pw = $m.Matches[0].Groups[1].Value } }
  $bin = Join-Path $build "aircore.ino.bin"
  $url = "http://$hub/aircore/update?pw=" + [uri]::EscapeDataString($pw); if ($Mac) { $url += "&mac=$Mac" }
  Write-Host "Sending to the gauge board through the hub ($hub): 1 to 2 minutes..."
  $r = & curl.exe -s -H "Expect:" --max-time 300 -w " HTTP %{http_code}" -F "firmware=@$bin" $url
  Write-Host $r
  if ($r -notmatch "HTTP 200") { exit 1 }
  $want = (Select-String -Path (Join-Path $sketch "aircore.ino") -Pattern 'AIRCORE_BUILD\s+(\d+)').Matches[0].Groups[1].Value
  Write-Host "Checking the gauge board's build in 10 s..."
  Start-Sleep 10
  try {
    $a = Invoke-RestMethod -Uri "http://$hub/aircore.json" -TimeoutSec 5
    $g = @($a.gauges | Where-Object { $_.age -lt 5000 }) | Select-Object -First 1
    if ($g -and "$($g.build)" -eq $want) { Write-Host "Gauge board updated, build $want" -ForegroundColor Green }
    else { Write-Host "Gauge board build is $(if ($g) { $g.build } else { 'unknown (not heard yet)' }), expected $want" -ForegroundColor Yellow }
  } catch { Write-Host "Could not ask the hub for the gauge board's build" -ForegroundColor Yellow }
  exit 0
}
if ($Port) {
  & arduino-cli upload -p $Port --fqbn $fqbn --input-dir $build $sketch
  if ($LASTEXITCODE -ne 0) { exit 1 }
  if ($Monitor) { & arduino-cli monitor -p $Port -c baudrate=115200 }
}
