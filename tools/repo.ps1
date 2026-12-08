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
