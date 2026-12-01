# Builds the screen firmware (esp32s3-amoled-bsp-base) and, with -Upload, sends it over Wi-Fi to the screens.
# Run from anywhere: paths are found from this script's folder. The build goes to build\screens in the repo (git-ignored).
#   .\tools\build-screens.ps1                                  build only
#   .\tools\build-screens.ps1 -Upload                          build, upload to the screens in tools\boards.json
#   .\tools\build-screens.ps1 -Upload -Ips 192.168.55.202      one screen
#   .\tools\build-screens.ps1 -Port COM4                       build and upload over USB
param([switch]$Upload, [string[]]$Ips = @(), [string]$Port = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot "boards.ps1")
if (-not $Ips) { $Ips = @((Get-Boards).screens) }
$sketch = Join-Path $root "esp32s3-amoled-bsp-base"
$build = Join-Path $root "build\screens"
$fqbn = "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB"
& arduino-cli compile --clean --fqbn $fqbn --build-path $build $sketch
if ($LASTEXITCODE -ne 0) { Write-Host "Build FAILED" -ForegroundColor Red; exit 1 }
if ($Port) { & arduino-cli upload -p $Port --fqbn $fqbn --input-dir $build $sketch; exit $LASTEXITCODE }
if ($Upload) {
  $bin = Join-Path $build "esp32s3-amoled-bsp-base.ino.bin"
  $pw = ""   # the update password: OTA_PASSWORD from the screens' wifi_config.h (empty if not set)
  $cfg = Join-Path $sketch "wifi_config.h"
  if (Test-Path $cfg) { $m = Select-String -Path $cfg -Pattern '^\s*#define\s+OTA_PASSWORD\s+"([^"]*)"' | Select-Object -First 1; if ($m) { $pw = $m.Matches[0].Groups[1].Value } }
  $bad = 0
  foreach ($ip in $Ips) { $r = & curl.exe -s -H "Expect:" -w " HTTP %{http_code}" -F "firmware=@$bin" ("http://$ip/update?pw=" + [uri]::EscapeDataString($pw)); Write-Host "$ip -> $r"; if ($r -notmatch "HTTP 200") { $bad++ } }
  if ($bad) { exit 1 }
}
