# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Builds the screen firmware (esp32s3-amoled-bsp-base) and, with -Upload, sends it over Wi-Fi to the screens.
# Run from your MSP-DASH folder (the one with README.md). The build goes to build\screens in the repo (git-ignored).
#   .\tools\build-screens.ps1                                  build only
#   .\tools\build-screens.ps1 -Upload                          build, upload to every screen the hub lists as online
#   .\tools\build-screens.ps1 -Upload -Names Left               one screen, by name
#   .\tools\build-screens.ps1 -Upload -Ips 192.168.1.202      by address
#   .\tools\build-screens.ps1 -List                            show the screens the hub knows, and stop
#   .\tools\build-screens.ps1 -Port COM4                       build and upload over USB
#   .\tools\build-screens.ps1 -Board 1.75 -Upload              the Waveshare 1.75" (default 1.43); screens that report
#                                                              another board (build 252 on) are skipped
param([switch]$Upload, [string[]]$Ips = @(), [string[]]$Names = @(), [string]$Port = "", [switch]$List, [ValidateSet("1.43", "1.75")][string]$Board)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "repo.ps1")
$root = Split-Path -Parent $PSScriptRoot
if (-not $Board) {   # not typed: this PC's hardware list (MSP-DASH-Setup), else the 1.43
  $hw = Get-LocalHardware
  $own = @(if ($hw) { $hw.screens })
  if ($own.Count -eq 1) { $Board = $own[0] }
  else { $Board = "1.43"; if ($own.Count -gt 1) { Write-Host "Both screens are in your hardware list: building the 1.43 (-Board 1.75 for the other)" -ForegroundColor Yellow } }
}
. (Join-Path $PSScriptRoot "boards.ps1")
if ($List) { Get-Screens -All | Format-Table name, ip, build, online -AutoSize; exit 0 }
Assert-RepoLibraries
if (-not $Ips -and $Upload) {
  $found = @(Get-Screens)
  if ($Names) { $found = @($found | Where-Object { $Names -contains $_.name }) }
  if (-not $found.Count) { Write-Host "No screens to update." -ForegroundColor Red; exit 1 }
  $found | ForEach-Object { Write-Host ("{0,-8} {1,-16} build {2}" -f $_.name, $_.ip, $_.build) }
  $Ips = @($found | ForEach-Object { $_.ip })
}
$sketch = Join-Path $root "esp32s3-amoled-bsp-base"
$build = Join-Path $root "build\screens"
$props = @()
$boardName = "waveshare-esp32-s3-touch-amoled-1.43"   # as BOARD_FW_NAME in the board profile
if ($Board -eq "1.75") {
  $build = Join-Path $root "build\screens-1.75"
  $props = @("--build-property", "compiler.c.extra_flags=-DMSP_BOARD_175", "--build-property", "compiler.cpp.extra_flags=-DMSP_BOARD_175")
  $boardName = "waveshare-esp32-s3-touch-amoled-1.75"
}
Write-Host "Building for the Waveshare AMOLED $Board"
$fqbn = "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB"
Invoke-ArduinoCompile (@("--clean", "--fqbn", $fqbn) + $props + @("--build-path", $build, $sketch))
if ($LASTEXITCODE -ne 0) { Write-Host "Build FAILED" -ForegroundColor Red; exit 1 }
if ($Port) { & arduino-cli upload -p $Port --fqbn $fqbn --input-dir $build $sketch; exit $LASTEXITCODE }
if ($Upload) {
  $bin = Join-Path $build "esp32s3-amoled-bsp-base.ino.bin"
  $pw = ""   # the update password: OTA_PASSWORD from the screens' wifi_config.h (empty if not set)
  $cfg = Join-Path $sketch "wifi_config.h"
  if (Test-Path $cfg) { $m = Select-String -Path $cfg -Pattern '^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"' | Select-Object -First 1; if ($m) { $pw = $m.Matches[0].Groups[1].Value } }
  $bad = 0
  $want = (Select-String -Path (Join-Path $sketch "build_info.h") -Pattern 'FW_BUILD_NUMBER\s+(\d+)').Matches[0].Groups[1].Value
  $check = @()
  foreach ($ip in $Ips) {
    # a screen from build 252 on says which board it is: never send it another board's firmware (a blank screen)
    $fwj = & curl.exe -s --connect-timeout 5 "http://$ip/fw.json"
    if ($fwj -match '"board":"([^"]+)"' -and $Matches[1] -and $Matches[1] -ne $boardName) {
      Write-Host "$ip -> skipped: it is a $($Matches[1]), this build is for $boardName (use -Board)" -ForegroundColor Yellow; $bad++; continue
    }
    $r = & curl.exe -s -H "Expect:" --connect-timeout 10 -w " HTTP %{http_code}" -F "firmware=@$bin" ("http://$ip/update?pw=" + [uri]::EscapeDataString($pw))
    Write-Host "$ip -> $r"
    if ($r -match "HTTP 000") { $check += $ip }       # no reply: screens before 251 restart before answering; check below
    elseif ($r -notmatch "HTTP 200") { $bad++ }
  }
  if ($check.Count) {   # see what they run now, instead of sending the file again
    Write-Host "No reply from $($check -join ', '): checking their build in 10 s..."
    Start-Sleep 10
    $script:Found = $null
    $now = @(Find-Boards)
    foreach ($ip in $check) {
      $b = $now | Where-Object { $_.ip -eq $ip } | Select-Object -First 1
      if ($b -and $b.build -eq $want) { Write-Host "$ip -> updated, build $want" -ForegroundColor Green }
      else { Write-Host "$ip -> NOT updated (build $(if ($b) { $b.build } else { 'unknown: not answering' }))" -ForegroundColor Red; $bad++ }
    }
  }
  if ($bad) { exit 1 }
}
