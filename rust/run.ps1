[CmdletBinding()]
param(
    [switch]$Core,
    [switch]$Release
)
& (Join-Path $PSScriptRoot 'build.ps1') -Core:$Core -Release:$Release -Run
