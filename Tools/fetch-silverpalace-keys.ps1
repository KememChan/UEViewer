param(
    [string]$OutFile = "keys.json",
    [switch]$Cn
)

$ErrorActionPreference = "Stop"

$base = "https://raw.githubusercontent.com/formagGinoo/silverpalace-keys/main"
$endpoint = if ($Cn) { "$base/cn/keys.json" } else { "$base/global/keys.json" }

Invoke-WebRequest -UseBasicParsing $endpoint -OutFile $OutFile
$resolved = (Resolve-Path $OutFile).Path
Write-Output "Saved Silver Palace keys to $resolved"
