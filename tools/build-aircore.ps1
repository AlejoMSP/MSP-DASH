# Builds the stock gauge board firmware (aircore, ESP32 DevKitC) and uploads it over USB.
# Run from anywhere: paths are found from this script's folder. The build goes to build\aircore in the repo.
#   .\tools\build-aircore.ps1 -Port COM6            build and upload
#   .\tools\build-aircore.ps1 -Port COM6 -Monitor   then open the serial monitor
#   .\tools\build-aircore.ps1                       build only
param([string]$Port = "", [switch]$Monitor)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$sketch = Join-Path $root "aircore"
$build = Join-Path $root "build\aircore"
$fqbn = "esp32:esp32:esp32"
& arduino-cli compile --clean --fqbn $fqbn --build-path $build $sketch
if ($LASTEXITCODE -ne 0) { Write-Host "Build FAILED" -ForegroundColor Red; exit 1 }
if ($Port) {
  & arduino-cli upload -p $Port --fqbn $fqbn --input-dir $build $sketch
  if ($LASTEXITCODE -ne 0) { exit 1 }
  if ($Monitor) { & arduino-cli monitor -p $Port -c baudrate=115200 }
}
