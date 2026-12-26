[CmdletBinding()]
param([ValidateSet('Debug','Release')][string]$Configuration='Release',[switch]$Check,[switch]$Publish)
& (Join-Path $PSScriptRoot 'scripts\build.ps1') @PSBoundParameters
