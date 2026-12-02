# Lists every MSP-DASH board on this network (broadcast search; hub 78 and screens 271 on).
#   .\tools\find-boards.ps1
. (Join-Path $PSScriptRoot "boards.ps1")
$b = @(Find-Boards -Ms 2000)
if (-not $b.Count) { Write-Host "No board answered. Older firmware does not answer yet; a firewall may block UDP 47474 replies." -ForegroundColor Yellow; exit 1 }
$b | Sort-Object kind, name | Format-Table kind, name, ip, build -AutoSize
