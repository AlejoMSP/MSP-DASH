# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Finding the boards for the build scripts. No fixed addresses:
#   1. tools\boards.json, if you made one (optional override: "hub", "screens")
#   2. a broadcast search: "MSPDASH?" to UDP port 47474; the hub (78 on) and screens (271 on) answer with their name and
#      build. Needs nothing from the router.
#   3. the hub's board list (/boards.json) for the screens; the .local names as the last resort
$script:DiscoverPort = 47474
$script:Found = $null
function Get-BoardsFile {
  $f = Join-Path $PSScriptRoot "boards.json"
  if (Test-Path $f) { try { return Get-Content $f -Raw | ConvertFrom-Json } catch { Write-Host "tools\boards.json is not valid JSON: ignored" -ForegroundColor Yellow } }
  return $null
}
# Every board that answers the broadcast within $Ms: objects { kind, name, ip, build }.
function Find-Boards([int]$Ms = 2000) {
  if ($script:Found) { return $script:Found }
  $out = @()
  $udp = New-Object System.Net.Sockets.UdpClient
  try {
    $udp.EnableBroadcast = $true
    $udp.Client.ReceiveTimeout = 300
    $ask = [Text.Encoding]::ASCII.GetBytes("MSPDASH?")
    $targets = @([System.Net.IPAddress]::Broadcast)
    try {   # also each network's own broadcast address (some PCs send 255.255.255.255 out of one adapter only)
      Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop | Where-Object { $_.IPAddress -notlike "127.*" -and $_.IPAddress -notlike "169.254.*" -and $_.PrefixLength -ge 16 -and $_.PrefixLength -le 30 } | ForEach-Object {
        $ip = [System.Net.IPAddress]::Parse($_.IPAddress).GetAddressBytes(); [Array]::Reverse($ip)
        $v = [BitConverter]::ToUInt32($ip, 0); $host_ = [uint32]([math]::Pow(2, 32 - $_.PrefixLength) - 1)
        $b = [BitConverter]::GetBytes([uint32]($v -bor $host_)); [Array]::Reverse($b)
        $targets += New-Object System.Net.IPAddress (,$b)
      }
    } catch {}
    # Wi-Fi drops broadcasts now and then: the question goes out 3 times, and also straight to every board seen last
    # time (tools\.boards-cache.json), which arrives reliably even when broadcasts do not.
    $cache = Join-Path $PSScriptRoot ".boards-cache.json"
    if (Test-Path $cache) { try { foreach ($c in @(Get-Content $cache -Raw | ConvertFrom-Json)) { $targets += [System.Net.IPAddress]::Parse($c.ip) } } catch {} }
    $sendAll = { foreach ($t in $targets) { try { [void]$udp.Send($ask, $ask.Length, (New-Object System.Net.IPEndPoint $t, $script:DiscoverPort)) } catch {} } }
    & $sendAll
    $start = Get-Date; $round = 1
    $end = $start.AddMilliseconds($Ms)
    while ((Get-Date) -lt $end) {
      if ($round -lt 3 -and ((Get-Date) - $start).TotalMilliseconds -ge 400 * $round) { & $sendAll; $round++ }
      try {
        $from = New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Any), 0
        $txt = [Text.Encoding]::ASCII.GetString($udp.Receive([ref]$from))
        $p = $txt -split ' '
        if ($p.Count -ge 4 -and $p[0] -eq "MSPDASH" -and -not ($out | Where-Object { $_.ip -eq $from.Address.ToString() })) {
          $out += [pscustomobject]@{ kind = $p[1]; name = $p[2]; ip = $from.Address.ToString(); build = $p[3] }
        }
      } catch {}
    }
  } finally { $udp.Close() }
  if ($out.Count) { try { $out | ConvertTo-Json | Set-Content $cache } catch {} }
  $script:Found = $out
  return $out
}
function Get-HubAddress {
  $b = Get-BoardsFile
  if ($b -and $b.hub) { return $b.hub }
  $h = @(Find-Boards | Where-Object { $_.kind -eq "hub" })
  if ($h.Count) { return $h[0].ip }
  return "msp-dash-hub.local"
}
# The screens: { name, ip, build, online }. Offline ones only with -All.
function Get-Screens([switch]$All) {
  $b = Get-BoardsFile
  if ($b -and $b.screens) { return @($b.screens | ForEach-Object { [pscustomobject]@{ name = $_; ip = $_; build = $null; online = $true } }) }
  $found = @(Find-Boards | Where-Object { $_.kind -eq "screen" } | ForEach-Object { [pscustomobject]@{ name = $_.name; ip = $_.ip; build = $_.build; online = $true } })
  $hub = Get-HubAddress
  try {   # the hub also knows screens that did not answer (older builds)
    $j = Invoke-RestMethod -Uri "http://$hub/boards.json" -TimeoutSec 5
    foreach ($s in @($j.screens)) {
      if (-not $s.ip -or $s.ip -eq "0.0.0.0" -or -not ($All -or $s.online)) { continue }
      if (-not ($found | Where-Object { $_.ip -eq $s.ip })) { $found += [pscustomobject]@{ name = $s.name; ip = $s.ip; build = $s.build; online = $s.online } }
    }
  } catch { if (-not $found.Count) { Write-Host "Could not reach the hub at $hub to ask for the screens." -ForegroundColor Yellow } }
  if ($found.Count) { return $found }
  return @("left", "center", "right" | ForEach-Object { [pscustomobject]@{ name = $_; ip = "msp-dash-$_.local"; build = $null; online = $true } })
}
