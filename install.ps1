# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# install.ps1 - puts MSP-DASH on a Windows PC in one go: Git if missing, the repo in C:\code\MSP-DASH (or pulls it if
# it is already there), then tools\setup-pc.ps1 (Arduino CLI, ESP32 core, the libraries inside the repo).
#
# Paste into any PowerShell window:
#   irm https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/main/install.ps1 | iex
# With options (another folder, board design tools, test tools):
#   & ([scriptblock]::Create((irm https://raw.githubusercontent.com/AlejoMSP/MSP-DASH/main/install.ps1))) -Path D:\projects -Hardware -Tests
#
# Safe to run again. It never overwrites a folder that is not this repo.
param([string]$Path = "C:\code", [switch]$Hardware, [switch]$Tests)
$ErrorActionPreference = "Continue"
$url = "https://github.com/AlejoMSP/MSP-DASH.git"
$repo = Join-Path $Path "MSP-DASH"
function Say($t, $c = "Cyan") { Write-Host ""; Write-Host "== $t" -ForegroundColor $c }

Say "Git"
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    Write-Host "winget is missing: install 'App Installer' from the Microsoft Store, then run this again." -ForegroundColor Red; return
  }
  winget install --id Git.Git --exact --silent --accept-package-agreements --accept-source-agreements
  $env:Path = [Environment]::GetEnvironmentVariable("Path", "Machine") + ";" + [Environment]::GetEnvironmentVariable("Path", "User")
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Write-Host "Git is installed but not on PATH yet: close PowerShell, open a new one, and run the install line again." -ForegroundColor Yellow; return
  }
}
git --version

Say "The repo in $repo"
New-Item -ItemType Directory -Force $Path | Out-Null
if (Test-Path (Join-Path $repo ".git")) {
  $origin = (git -C $repo remote get-url origin 2>$null)
  if ($origin -notmatch "AlejoMSP/MSP-DASH") { Write-Host "$repo is a different git repo ($origin): left alone. Use -Path for another folder." -ForegroundColor Red; return }
  Write-Host "Already there: updating"
  git -C $repo pull origin main
} elseif ((Test-Path $repo) -and (Get-ChildItem $repo -Force | Select-Object -First 1)) {
  Write-Host "$repo exists and is not the MSP-DASH repo: left alone. Move it away, or use -Path for another folder." -ForegroundColor Red; return
} else {
  git clone $url $repo
  if (-not (Test-Path (Join-Path $repo ".git"))) { Write-Host "Clone failed (no internet, or GitHub not reachable)." -ForegroundColor Red; return }
}

Say "Tools and libraries (tools\setup-pc.ps1)"
$args2 = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $repo "tools\setup-pc.ps1"))
if ($Hardware) { $args2 += "-Hardware" }
if ($Tests) { $args2 += "-Tests" }
$p = Start-Process powershell -ArgumentList $args2 -WorkingDirectory $repo -NoNewWindow -Wait -PassThru
if ($p.ExitCode -ne 0) { Write-Host "setup-pc stopped early: read its last lines above, then run the install line again." -ForegroundColor Yellow; return }

Say "Done" "Green"
Write-Host "Everything from here runs in your MSP-DASH folder:"
Write-Host "  cd $repo"
Write-Host "  copy esp32-input\wifi_config.h.example esp32-input\wifi_config.h      (then put your Wi-Fi name and password in it)"
Write-Host "  .\tools\build-hub.ps1"
Write-Host "Then see README.md for the screens and the gauge board."
