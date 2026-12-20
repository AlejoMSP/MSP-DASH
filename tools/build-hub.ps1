# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Builds the hub firmware (esp32-input) and, with -Upload, sends it over WiFi (with OTA_PASSWORD from its wifi_config.h).
# Copies the files it shares with the screens into the hub folder first (the list is esp32-input/shared_files.txt, also
# used by tests/host/hub_typecheck.sh; the copies are git-ignored), so the build can never pick up a stale copy.
#
#   .\tools\build-hub.ps1                 build only
#   .\tools\build-hub.ps1 -Upload         build and upload to the hub (found as msp-dash-hub.local; -Ip to give an address)
#   .\tools\build-hub.ps1 -Upload -Ip 192.168.4.1
param(
  [switch]$Upload,
  [string]$Ip = "",
  [string]$BuildPath = ""
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "repo.ps1"); Assert-RepoLibraries
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot "boards.ps1")
if (-not $Ip) { $Ip = Get-HubAddress }
if (-not $BuildPath) { $BuildPath = Join-Path $root "build\hub" }   # inside the repo (git-ignored), wherever it is cloned
$screens = Join-Path $root "esp32s3-amoled-bsp-base"
$hub = Join-Path $root "esp32-input"

$shared = Get-Content (Join-Path $hub "shared_files.txt") | Where-Object { $_.Trim() -and -not $_.StartsWith("#") } | ForEach-Object { $_.Trim() }
foreach ($f in $shared) { Copy-Item (Join-Path $screens $f) $hub -Force }
Write-Host "Copied $($shared.Count) shared files into esp32-input"

$fqbn = "esp32:esp32:esp32:FlashFreq=40,FlashMode=dio,PartitionScheme=min_spiffs"
Invoke-ArduinoCompile @("--clean", "--fqbn", $fqbn, "--build-path", $BuildPath, $hub)
if ($LASTEXITCODE -ne 0) { Write-Host "Build FAILED" -ForegroundColor Red; exit 1 }

if ($Upload) {
  $bin = Join-Path $BuildPath "esp32-input.ino.bin"
  # the update password: OTA_PASSWORD from the hub's wifi_config.h (empty if not set there)
  $pw = ""
  $cfg = Join-Path $hub "wifi_config.h"
  if (Test-Path $cfg) {
    $m = Select-String -Path $cfg -Pattern '^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"' | Select-Object -First 1
    if ($m) { $pw = $m.Matches[0].Groups[1].Value }
  }
  $url = "http://$Ip/update?pw=" + [uri]::EscapeDataString($pw)
  $r = & curl.exe -s -H "Expect:" --connect-timeout 10 -w " HTTP %{http_code}" -F "firmware=@$bin" $url
  if ($r -match "HTTP 000") { Write-Host "No answer from $Ip, trying once more in 3 s..." -ForegroundColor Yellow; Start-Sleep 3; $r = & curl.exe -s -H "Expect:" --connect-timeout 10 -w " HTTP %{http_code}" -F "firmware=@$bin" $url }
  Write-Host "$Ip -> $r"
  if ($r -notmatch "OK HTTP 200") { exit 1 }
}
