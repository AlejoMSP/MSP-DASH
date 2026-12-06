# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Lists every MSP-DASH board on this network (broadcast search; hub 78 and screens 271 on).
#   .\tools\find-boards.ps1
. (Join-Path $PSScriptRoot "repo.ps1")
. (Join-Path $PSScriptRoot "boards.ps1")
$b = @(Find-Boards -Ms 2500)
if (-not $b.Count) { Write-Host "No board answered. Older firmware does not answer yet; a firewall may block UDP 47474 replies." -ForegroundColor Yellow; exit 1 }
$hub = $b | Where-Object { $_.kind -eq "hub" } | Select-Object -First 1
if ($hub) {   # the gauge board has no Wi-Fi: the hub lists the ones it hears over ESP-NOW
  try {
    $a = Invoke-RestMethod -Uri "http://$($hub.ip)/aircore.json" -TimeoutSec 5
    $seen = @{}
    foreach ($g in @($a.gauges)) {
      if ($seen[$g.mac]) { continue }; $seen[$g.mac] = 1
      $b += [pscustomobject]@{ kind = "gauges"; name = $g.mac; ip = "via hub $($hub.ip)" + $(if ($g.age -gt 5000) { " (not heard)" } else { "" }); build = $g.build }
    }
  } catch {}
}
$b | Sort-Object kind, name | Format-Table kind, name, ip, build -AutoSize
