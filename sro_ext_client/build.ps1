param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$Check,
    [switch]$NoDeploy
)
$ErrorActionPreference = 'Stop'

# Validate sources, headers and Visual Studio filters before compilation.
& (Join-Path $PSScriptRoot '..\tools\validate-client-project.ps1') -ProjectDirectory $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio with Desktop development with C++.' }
$msbuild = & $vswhere -latest -prerelease -products '*' -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (!$msbuild) { throw 'MSBuild with the Visual C++ Win32 toolchain was not found.' }

function Invoke-NativeBuild([string]$ProjectPath, [string]$BuildConfiguration) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $msbuild
    $info.Arguments = '"' + $ProjectPath + '" /p:Configuration=' + $BuildConfiguration + ' /p:Platform=Win32 /m /nologo /v:minimal'
    $info.WorkingDirectory = $PSScriptRoot
    $info.UseShellExecute = $false
    # Rebuild the case-insensitive Windows environment to remove duplicate Path/PATH keys inherited from launchers.
    $info.EnvironmentVariables.Clear()
    foreach ($entry in [Environment]::GetEnvironmentVariables().GetEnumerator()) {
        $info.EnvironmentVariables[$entry.Key] = $entry.Value
    }
    $process = [System.Diagnostics.Process]::Start($info)
    try {
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) { throw "MSBuild failed with exit code $($process.ExitCode)" }
    } finally { $process.Dispose() }
}

Invoke-NativeBuild (Join-Path $PSScriptRoot 'sro_ext_client.sln') $Configuration
if ($Check) {
    Invoke-NativeBuild (Join-Path $PSScriptRoot 'tests\client_checks.vcxproj') 'Release'
    & (Join-Path $PSScriptRoot '..\Output\Checks\client_checks.exe')
    if ($LASTEXITCODE -ne 0) { throw "Client checks failed with exit code $LASTEXITCODE" }
    & (Join-Path $PSScriptRoot '..\tools\tests\client-build-checks.ps1')
}
Write-Host "Output: $(Join-Path $PSScriptRoot "..\Output\$Configuration\ext_client.dll")"

# Normal builds must deploy successfully to both client directories.
$builtDll = Join-Path $PSScriptRoot "..\Output\$Configuration\ext_client.dll"
$deployTargets = @(
    'Z:\E\Workspace\Silkroad\RIGID_v234',
    'C:\Users\alpka\Desktop\Game\debug'
)
if (!$NoDeploy) {
    & (Join-Path $PSScriptRoot '..\tools\deploy-client.ps1') -BuiltDll $builtDll -TargetDirectories $deployTargets
}

