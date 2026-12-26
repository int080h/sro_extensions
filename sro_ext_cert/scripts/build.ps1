[CmdletBinding()]
param(
    [ValidateSet('Debug','Release')][string]$Configuration='Release',
    [switch]$Check,
    [switch]$Publish
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$solution=Join-Path $projectRoot 'SroExtCert.slnx'
& dotnet build $solution --configuration $Configuration
if ($LASTEXITCODE -ne 0) { throw 'Solution build failed.' }
$serviceBin=Join-Path $projectRoot "artifacts\bin\SroExtCert.Service\$Configuration\net10.0"
$desktopBin=Join-Path $projectRoot "artifacts\bin\SroExtCert.Desktop\$Configuration\net10.0-windows"
function Initialize-Configuration([string]$directory) {
    foreach ($name in @('certification.json','appsettings.json')) {
        $source=Join-Path $projectRoot ('config\local\'+$name)
        if ($name -eq 'appsettings.json' -and !(Test-Path -LiteralPath $source)) { $source=Join-Path $projectRoot 'config\appsettings.example.json' }
        $target=Join-Path $directory $name
        if ((Test-Path -LiteralPath $source) -and !(Test-Path -LiteralPath $target)) { Copy-Item -LiteralPath $source -Destination $target }
    }
}
Initialize-Configuration $serviceBin
Initialize-Configuration $desktopBin
if ($Check) {
    & dotnet run --project (Join-Path $projectRoot 'tests\SroExtCert.Checks\SroExtCert.Checks.csproj') --configuration $Configuration --no-build
    if ($LASTEXITCODE -ne 0) { throw 'Cert regression checks failed.' }
    $previewConfiguration=Join-Path $projectRoot 'config\local\certification.json'
    if (!(Test-Path -LiteralPath $previewConfiguration)) { $previewConfiguration=Join-Path $projectRoot 'config\certification.example.json' }
    & dotnet run --project (Join-Path $projectRoot 'tests\SroExtCert.DesktopChecks\SroExtCert.DesktopChecks.csproj') --configuration $Configuration --no-build -- (Join-Path $projectRoot 'config\certification.example.json') (Join-Path $projectRoot 'artifacts\ui-checks') $previewConfiguration
    if ($LASTEXITCODE -ne 0) { throw 'Desktop component checks failed.' }
    & (Join-Path $serviceBin 'sro_ext_cert.exe') --validate
    if ($LASTEXITCODE -ne 0) { throw 'Development configuration validation failed.' }
}
if ($Publish) {
    $release=Join-Path $projectRoot 'artifacts\release\win-x64'
    & dotnet publish (Join-Path $projectRoot 'src\SroExtCert.Service\SroExtCert.Service.csproj') --configuration $Configuration --runtime win-x64 --self-contained true -p:PublishSingleFile=true --output $release
    if ($LASTEXITCODE -ne 0) { throw 'Service publish failed.' }
    & dotnet publish (Join-Path $projectRoot 'src\SroExtCert.Desktop\SroExtCert.Desktop.csproj') --configuration $Configuration --runtime win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true --output $release
    if ($LASTEXITCODE -ne 0) { throw 'Desktop publish failed.' }
    Initialize-Configuration $release
    Copy-Item -LiteralPath (Join-Path $projectRoot 'README.md') -Destination $release -Force
    foreach ($name in @('REFERENCE.md','THIRD-PARTY-NOTICES.md','USER-GUIDE.md','NATIVE-STATUS.md')) { Copy-Item -LiteralPath (Join-Path $projectRoot ('docs\'+$name)) -Destination $release -Force }
    foreach ($name in @('Start-Cert.cmd','Validate-Cert.cmd','Open-Cert-Manager.cmd')) { Copy-Item -LiteralPath (Join-Path $projectRoot ('packaging\'+$name)) -Destination $release -Force }
    Copy-Item -LiteralPath (Join-Path $projectRoot 'config\appsettings.example.json') -Destination $release -Force
    & (Join-Path $release 'sro_ext_cert.exe') --validate
    if ($LASTEXITCODE -ne 0) { throw 'Published configuration validation failed.' }
    Write-Output "GUI: $release\sro_ext_cert_manager.exe"
    Write-Output "Console service: $release\sro_ext_cert.exe"
}

