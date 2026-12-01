# Board addresses for the build scripts: tools/boards.json (yours, git-ignored); on first use it is made from
# tools/boards.example.json, then edit it for your network.
function Get-Boards {
  $dir = $PSScriptRoot
  $mine = Join-Path $dir "boards.json"
  if (-not (Test-Path $mine)) {
    Copy-Item (Join-Path $dir "boards.example.json") $mine
    Write-Host "Made tools\boards.json from the example: check the addresses in it match your boards." -ForegroundColor Yellow
  }
  return Get-Content $mine -Raw | ConvertFrom-Json
}
