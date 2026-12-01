# Finding the boards for the build scripts. No fixed addresses needed:
#   the hub:     tools\boards.json "hub" if set, else msp-dash-hub.local (the hub answers to that name, hub 75 on)
#   the screens: the hub's board list (/boards.json: every screen that has said hello, with its address and name);
#                if the hub cannot be reached, tools\boards.json "screens", else msp-dash-left / -center / -right.local
# tools\boards.json is optional (git-ignored): only for overriding. Example: tools\boards.example.json.
function Get-BoardsFile {
  $f = Join-Path $PSScriptRoot "boards.json"
  if (Test-Path $f) { try { return Get-Content $f -Raw | ConvertFrom-Json } catch { Write-Host "tools\boards.json is not valid JSON: ignored" -ForegroundColor Yellow } }
  return $null
}
function Get-HubAddress {
  $b = Get-BoardsFile
  if ($b -and $b.hub) { return $b.hub }
  return "msp-dash-hub.local"
}
# Returns objects { name, ip, build, online } for the screens the hub knows; offline ones are skipped unless -All.
function Get-Screens([switch]$All) {
  $hub = Get-HubAddress
  try {
    $j = Invoke-RestMethod -Uri "http://$hub/boards.json" -TimeoutSec 5
    $list = @($j.screens | Where-Object { $_.ip -and $_.ip -ne "0.0.0.0" -and ($All -or $_.online) } |
              ForEach-Object { [pscustomobject]@{ name = $_.name; ip = $_.ip; build = $_.build; online = $_.online } })
    if ($list.Count) { return $list }
    Write-Host "The hub ($hub) lists no screens online." -ForegroundColor Yellow
  } catch { Write-Host "Could not reach the hub at $hub to ask for the screens." -ForegroundColor Yellow }
  $b = Get-BoardsFile
  if ($b -and $b.screens) { return @($b.screens | ForEach-Object { [pscustomobject]@{ name = $_; ip = $_; build = $null; online = $true } }) }
  return @("left", "center", "right" | ForEach-Object { [pscustomobject]@{ name = $_; ip = "msp-dash-$_.local"; build = $null; online = $true } })
}
