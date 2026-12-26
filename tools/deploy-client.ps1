param(
    [Parameter(Mandatory = $true)][string]$BuiltDll,
    [Parameter(Mandatory = $true)][string[]]$TargetDirectories
)
$ErrorActionPreference = 'Stop'
$builtPath = (Resolve-Path -LiteralPath $BuiltDll).Path
$expectedHash = (Get-FileHash -LiteralPath $builtPath -Algorithm SHA256).Hash
$failures = @()
foreach ($directory in $TargetDirectories) {
    $stagedPath = $null
    try {
        if (!(Test-Path -LiteralPath $directory -PathType Container)) { throw "Deployment directory unavailable: $directory" }
        $targetRoot = (Resolve-Path -LiteralPath $directory).Path
        $destination = Join-Path $targetRoot 'ext_client.dll'
        $stagedPath = Join-Path $targetRoot ('.ext_client.' + [guid]::NewGuid().ToString('N') + '.dll')
        # Prepare and verify the entire replacement before touching a loaded DLL.
        Copy-Item -LiteralPath $builtPath -Destination $stagedPath
        if ((Get-FileHash -LiteralPath $stagedPath -Algorithm SHA256).Hash -ne $expectedHash) { throw 'Staged DLL hash mismatch' }
        try {
            Move-Item -LiteralPath $stagedPath -Destination $destination -Force
        } catch {
            if (!(Test-Path -LiteralPath $destination -PathType Leaf)) { throw }
            $backup = Join-Path $targetRoot 'ext_client.old.dll'
            if (Test-Path -LiteralPath $backup) { Remove-Item -LiteralPath $backup -Force }
            Move-Item -LiteralPath $destination -Destination $backup -Force
            try {
                Move-Item -LiteralPath $stagedPath -Destination $destination
            } catch {
                # Restore the previous file if replacement fails after the rename.
                Move-Item -LiteralPath $backup -Destination $destination -Force
                throw
            }
        }
        if ((Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $expectedHash) { throw 'Deployed DLL hash mismatch' }
        Write-Host "Deployed and verified: $destination"
    } catch {
        $failures += "$directory : $_"
        Write-Warning $failures[-1]
    } finally {
        if ($stagedPath -and (Test-Path -LiteralPath $stagedPath)) { Remove-Item -LiteralPath $stagedPath -Force }
    }
}
if ($failures.Count) { throw "DLL deployment failed for $($failures.Count) target(s): $($failures -join '; ')" }
