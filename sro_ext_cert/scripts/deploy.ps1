[CmdletBinding()]
param([string]$Destination='C:\Joymax_Bins\Cert_Custom')
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$sourceDirectory=Join-Path $projectRoot 'artifacts\release\win-x64'
$Destination=[IO.Path]::GetFullPath($Destination)
if ($Destination.TrimEnd('\') -ieq 'C:\Joymax_Bins\Cert') { throw 'Use a separate destination for the custom application.' }
foreach ($name in @('sro_ext_cert.exe','sro_ext_cert_manager.exe','certification.json')) {
    if (!(Test-Path -LiteralPath (Join-Path $sourceDirectory $name))) { throw 'Run build.ps1 -Check -Publish first.' }
}
$running=Get-CimInstance Win32_Process | Where-Object { $_.Name -in @('sro_ext_cert.exe','sro_ext_cert_manager.exe') -and $_.ExecutablePath -and [IO.Path]::GetDirectoryName($_.ExecutablePath) -ieq $Destination }
if ($running) { throw 'Close the manager and stop Cert before updating this deployment.' }
[void][IO.Directory]::CreateDirectory($Destination)
$backup=Join-Path $Destination ('backups\deployment-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')+'-'+[Guid]::NewGuid().ToString('N'))
$files=@('sro_ext_cert.exe','sro_ext_cert_manager.exe','sro_ext_cert.pdb','sro_ext_cert_manager.pdb','SroExtCert.Core.pdb','Start-Cert.cmd','Validate-Cert.cmd','Open-Cert-Manager.cmd','README.md','REFERENCE.md','THIRD-PARTY-NOTICES.md','USER-GUIDE.md','NATIVE-STATUS.md','appsettings.example.json')
foreach ($name in $files) {
    $source=Join-Path $sourceDirectory $name
    if (!(Test-Path -LiteralPath $source)) { continue }
    $target=Join-Path $Destination $name
    if (Test-Path -LiteralPath $target) { [void][IO.Directory]::CreateDirectory($backup); Copy-Item -LiteralPath $target -Destination (Join-Path $backup $name) }
    Copy-Item -LiteralPath $source -Destination $target -Force
}
foreach ($name in @('certification.json','appsettings.json')) {
    $target=Join-Path $Destination $name
    if (!(Test-Path -LiteralPath $target)) { Copy-Item -LiteralPath (Join-Path $sourceDirectory $name) -Destination $target }
}
$obsoleteNotice=Join-Path $Destination 'UPSTREAM.md'
if (Test-Path -LiteralPath $obsoleteNotice) {
    [void][IO.Directory]::CreateDirectory($backup)
    Move-Item -LiteralPath $obsoleteNotice -Destination (Join-Path $backup 'UPSTREAM.md')
}
& (Join-Path $Destination 'sro_ext_cert.exe') --validate
if ($LASTEXITCODE -ne 0) { throw 'Deployed configuration validation failed.' }
Write-Output "Deployed to $Destination. Open sro_ext_cert_manager.exe for guided editing."
Write-Output 'The original Cert and server startup scripts were not changed.'

