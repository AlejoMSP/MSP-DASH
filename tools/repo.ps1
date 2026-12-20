# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# repo.ps1 - shared by the scripts in tools\ (dot-sourced at their top):
#   - they must be run from your MSP-DASH folder (the one with README.md), so every path and command is the same for
#     everyone: open PowerShell there and run .\tools\<script>.ps1
#   - arduino-cli keeps this project's libraries inside the repo (.arduino\libraries, git-ignored), not in the PC's
#     shared Documents\Arduino\libraries: every PC builds with exactly the pinned versions, and other Arduino projects
#     neither see nor change them. The ESP32 core stays in arduino-cli's usual place (shared, large).
$script:RepoRoot = Split-Path -Parent $PSScriptRoot
$here = (Get-Location).Path.TrimEnd('\')
if ($here -ne $script:RepoRoot.TrimEnd('\')) {
  Write-Host "Run this from your MSP-DASH folder (the one with README.md):" -ForegroundColor Red
  Write-Host "  cd `"$script:RepoRoot`""
  Write-Host "  .\tools\$(Split-Path -Leaf $MyInvocation.PSCommandPath)"
  exit 1
}
$env:ARDUINO_DIRECTORIES_USER = Join-Path $script:RepoRoot ".arduino"
# This PC's hardware list (msp-dash.local.json, written by MSP-DASH-Setup.exe; git-ignored): which screens, which
# gauge driver. The build scripts use it when no -Board / -S3 / -Zero is typed. $null when there is none.
function Get-LocalHardware {
  $f = Join-Path $script:RepoRoot "msp-dash.local.json"
  if (-not (Test-Path $f)) { return $null }
  try { return Get-Content $f -Raw | ConvertFrom-Json } catch { Write-Host "msp-dash.local.json could not be read: ignored" -ForegroundColor Yellow; return $null }
}
function Assert-RepoLibraries {
  if (-not (Test-Path (Join-Path $env:ARDUINO_DIRECTORIES_USER "libraries\lvgl"))) {
    Write-Host "This repo's libraries are not installed yet. Run once:  powershell -ExecutionPolicy Bypass -File tools\setup-pc.ps1" -ForegroundColor Red
    exit 1
  }
}
# arduino-cli compile, with one automatic retry when its shared cache is broken. A build that was cut off can leave a bad
# compiled ESP32 core in arduino-cli's cache (%LOCALAPPDATA%\arduino\cores); --clean does not touch it, so the link then
# fails with every core name missing (millis, String, Serial...). Seen 2026-12-20. Sets $LASTEXITCODE like arduino-cli.
function Invoke-ArduinoCompile([string[]]$CompileArgs) {
  for ($try = 1; $try -le 2; $try++) {
    $lines = New-Object System.Collections.Generic.List[string]
    $eap = $ErrorActionPreference; $ErrorActionPreference = "Continue"   # arduino-cli writes progress to stderr
    & arduino-cli compile @CompileArgs 2>&1 | ForEach-Object { $s = "$_"; $lines.Add($s); Write-Host $s }
    $code = $LASTEXITCODE
    $ErrorActionPreference = $eap
    if ($code -eq 0) { return }
    $text = $lines -join "`n"
    $brokenCore = $text -match "undefined reference to ``(millis|delay|pinMode)'" -or $text -match "core\.a.*(No such file|file format not recognized|malformed)"
    if ($try -eq 2 -or -not $brokenCore) { $global:LASTEXITCODE = $code; return }
    Write-Host "The Arduino core in arduino-cli's cache looks broken: clearing the cache and building once more..." -ForegroundColor Yellow
    & arduino-cli cache clean 2>&1 | Out-Null
    foreach ($d in @("cores", "sketches")) { Remove-Item -Recurse -Force (Join-Path $env:LOCALAPPDATA "arduino\$d") -ErrorAction SilentlyContinue }
  }
}
