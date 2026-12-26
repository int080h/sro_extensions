$ErrorActionPreference = 'Stop'
$toolsRoot = Split-Path -Parent $PSScriptRoot
$checksRoot = [IO.Path]::GetFullPath((Join-Path $toolsRoot '..\Output\Checks'))
$fixtureRoot = Join-Path $checksRoot ('build-fixture-' + [guid]::NewGuid().ToString('N'))
$sourceRoot = Join-Path $fixtureRoot '20-Program\core'
New-Item -ItemType Directory -Path $sourceRoot -Force | Out-Null

function Expect-Failure([scriptblock]$Action, [string]$Message) {
    $failed = $false
    try { & $Action | Out-Null } catch { $failed = $true }
    if (!$failed) { throw "Expected rejection: $Message" }
}
try {
    Set-Content -LiteralPath (Join-Path $sourceRoot 'sample.cpp') -Value '// fixture'
    $projectPath = Join-Path $fixtureRoot 'ext_client.vcxproj'
    $filterPath = Join-Path $fixtureRoot 'ext_client.vcxproj.filters'
    $project = '<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003"><ItemGroup><ClCompile Include="20-Program\core\sample.cpp" /></ItemGroup></Project>'
    $filters = '<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003"><ItemGroup><Filter Include="20-Program\core" /><ClCompile Include="20-Program\core\sample.cpp"><Filter>20-Program\core</Filter></ClCompile></ItemGroup></Project>'
    Set-Content -LiteralPath $projectPath -Value $project
    Set-Content -LiteralPath $filterPath -Value $filters
    & (Join-Path $toolsRoot 'validate-client-project.ps1') -ProjectDirectory $fixtureRoot
    Set-Content -LiteralPath $filterPath -Value ($filters.Replace('<Filter>20-Program\core</Filter>', '<Filter>20-Program\render</Filter>'))
    Expect-Failure { & (Join-Path $toolsRoot 'validate-client-project.ps1') -ProjectDirectory $fixtureRoot } 'wrong folder'
    Set-Content -LiteralPath $filterPath -Value ($filters.Replace('<Filter Include="20-Program\core" />', ''))
    Expect-Failure { & (Join-Path $toolsRoot 'validate-client-project.ps1') -ProjectDirectory $fixtureRoot } 'undeclared folder'
    Set-Content -LiteralPath $filterPath -Value $filters
    Set-Content -LiteralPath $projectPath -Value ($project.Replace('</ItemGroup>', '<ClCompile Include="20-Program\core\sample.cpp" /></ItemGroup>'))
    Expect-Failure { & (Join-Path $toolsRoot 'validate-client-project.ps1') -ProjectDirectory $fixtureRoot } 'duplicate source'
    Set-Content -LiteralPath $projectPath -Value $project
    Set-Content -LiteralPath (Join-Path $sourceRoot 'missing.hpp') -Value '// not inventoried'
    Expect-Failure { & (Join-Path $toolsRoot 'validate-client-project.ps1') -ProjectDirectory $fixtureRoot } 'unlisted header'
    Write-Host 'PASS project inventory and folder alignment rejection checks'

    $built = Join-Path $fixtureRoot 'built.dll'
    Set-Content -LiteralPath $built -Value 'deployment fixture bytes'
    $target = Join-Path $fixtureRoot 'client'
    New-Item -ItemType Directory -Path $target | Out-Null
    $deploy = Join-Path $toolsRoot 'deploy-client.ps1'
    & $deploy -BuiltDll $built -TargetDirectories @($target)
    Set-Content -LiteralPath $built -Value 'updated deployment fixture bytes'
    & $deploy -BuiltDll $built -TargetDirectories @($target)
    if ((Get-FileHash -LiteralPath $built).Hash -ne (Get-FileHash -LiteralPath (Join-Path $target 'ext_client.dll')).Hash) {
        throw 'Deployment replacement differs from source'
    }
    $destination = Join-Path $target 'ext_client.dll'
    $previousHash = (Get-FileHash -LiteralPath $destination).Hash
    $locked = [IO.File]::Open($destination, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    try {
        Set-Content -LiteralPath $built -Value 'replacement while destination is locked'
        Expect-Failure { & $deploy -BuiltDll $built -TargetDirectories @($target) -WarningAction SilentlyContinue } 'unreplaceable locked DLL'
        if ((Get-FileHash -LiteralPath $destination).Hash -ne $previousHash) { throw 'Failed deployment damaged previous DLL' }
    } finally { $locked.Dispose() }
    & $deploy -BuiltDll $built -TargetDirectories @($target)
    Expect-Failure { & $deploy -BuiltDll $built -TargetDirectories @((Join-Path $fixtureRoot 'unavailable'), $target) -WarningAction SilentlyContinue } 'missing target'
    if ((Get-ChildItem -LiteralPath $target -Filter '.ext_client.*.dll').Count) { throw 'Staged deployment files were leaked' }
    Write-Host 'PASS verified deployment, replacement, locked-file preservation, missing-target failure and staged-file cleanup'
} finally {
    # Delete only this generated fixture, after checking its resolved absolute boundary.
    $resolved = (Resolve-Path -LiteralPath $fixtureRoot).Path
    if (!$resolved.StartsWith($checksRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or
        (Split-Path -Leaf $resolved) -notlike 'build-fixture-*') { throw "Unexpected fixture path: $resolved" }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
