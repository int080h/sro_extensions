[CmdletBinding()]
param([string]$Destination='C:\Joymax_Bins\Cert_Custom')

$exitCode = 0
try {
    & (Join-Path $PSScriptRoot 'scripts\deploy.ps1') @PSBoundParameters
    if ($LASTEXITCODE -ne 0) { $exitCode = $LASTEXITCODE }
}
catch {
    Write-Host ""
    Write-Host "[Deploy Error] $($_.Exception.Message)" -ForegroundColor Red
    $exitCode = 1
}

# When launched via Explorer right-click ("Run with PowerShell"), keep the window open so output is visible.
try {
    $parentPid = (Get-CimInstance Win32_Process -Filter "ProcessId = $PID").ParentProcessId
    $parentName = (Get-CimInstance Win32_Process -Filter "ProcessId = $parentPid").Name
    if ($parentName -ieq 'explorer.exe') {
        Write-Host ""
        Write-Host "Press Enter to exit..." -ForegroundColor Cyan
        [void][Console]::ReadLine()
    }
}
catch {
    # Ignored in restricted host environments
}

if ($exitCode -ne 0) { exit $exitCode }
