#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$SettingsPath = 'C:\Joymax_Bins\Cert\appsettings.json',
    [string]$OutputDirectory = (Join-Path (Split-Path -Parent $PSScriptRoot) 'data\migration\new-export')
)

$ErrorActionPreference = 'Stop'
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
[void][IO.Directory]::CreateDirectory($OutputDirectory)
$configPath = Join-Path $OutputDirectory 'certification.json'
$tablesPath = Join-Path $OutputDirectory 'certification.tables.json'
foreach ($path in @($configPath, $tablesPath)) {
    if (Test-Path -LiteralPath $path) {
        throw 'Export destination already exists. Choose a new -OutputDirectory to preserve existing data.'
    }
}

# Keep the original SQL column names in the complete archive. The separate
# runtime document uses stable property names and the existing Cert filters.
$definitions = @(
    @{ Table='_Content'; Collection='content'; Fields=[ordered]@{id='nID'; name='szName'} },
    @{ Table='_Module'; Collection='modules'; Fields=[ordered]@{id='nID'; name='szName'} },
    @{ Table='_Division'; Collection='divisions'; Fields=[ordered]@{id='nID'; name='szName'; dbConfig='szDBConfig'} },
    @{ Table='_Farm'; Collection='farms'; Fields=[ordered]@{id='nID'; divisionId='nDivisionID'; name='szName'; dbConfig='szDBConfig'} },
    @{ Table='_FarmContent'; Collection='farmContent'; Fields=[ordered]@{id='nID'; farmId='nFarmID'; contentId='nContentID'} },
    @{ Table='_Shard'; Collection='shards'; Fields=[ordered]@{id='nID'; farmId='nFarmID'; contentId='nContentID'; name='szName'; dbConfig='szDBConfig'; logDbConfig='szLogDBConfig'; maxUser='nMaxUser'} },
    @{ Table='_ServerMachine'; Collection='serverMachines'; Fields=[ordered]@{id='nID'; divisionId='nDivisionID'; name='szName'; publicIp='szPublicIP'; privateIp='szPrivateIP'} },
    @{ Table='_ServerBody'; Collection='serverBodies'; Fields=[ordered]@{id='nID'; divisionId='nDivisionID'; farmId='nFarmID'; shardId='nShardID'; machineId='nMachineID'; moduleId='nModuleID'; moduleType='nModuleType'; certifierId='nCertifierID'; listenerPort='nListenerPort'} },
    @{ Table='_ServerCord'; Collection='serverCords'; Fields=[ordered]@{id='nID'; outletId='nOutletID'; inletId='nInletID'; bindType='nBindType'} }
)

$settings = Get-Content -LiteralPath $SettingsPath -Raw | ConvertFrom-Json
$connectionBuilder = New-Object System.Data.SqlClient.SqlConnectionStringBuilder($settings.CertificationConfig.DbConfig)
$connectionBuilder['Initial Catalog'] = 'SILKROAD_CERTIFICATION'
$connectionBuilder['Application Name'] = 'sro_ext_cert one-time JSON export'
$connection = New-Object System.Data.SqlClient.SqlConnection($connectionBuilder.ConnectionString)
$transaction = $null
$tables = [ordered]@{}
try {
    $connection.Open()
    # A short read-only transaction keeps related tables consistent during export.
    $transaction = $connection.BeginTransaction([Data.IsolationLevel]::Serializable)
    foreach ($definition in $definitions) {
        $command = $connection.CreateCommand()
        $command.Transaction = $transaction
        $command.CommandTimeout = 30
        # Table names come exclusively from the fixed list above.
        $command.CommandText = 'SELECT * FROM [dbo].[' + $definition.Table + '] ORDER BY [nID]'
        $reader = $null
        try {
            $reader = $command.ExecuteReader()
            $rows = [Collections.Generic.List[object]]::new()
            while ($reader.Read()) {
                $row = [ordered]@{}
                for ($index = 0; $index -lt $reader.FieldCount; $index++) {
                    $row[$reader.GetName($index)] = $(if ($reader.IsDBNull($index)) { $null } else { $reader.GetValue($index) })
                }
                $rows.Add([pscustomobject]$row)
            }
            $tables[$definition.Table] = $rows.ToArray()
        } finally {
            if ($null -ne $reader) { $reader.Dispose() }
            $command.Dispose()
        }
    }
    $transaction.Commit()
} finally {
    if ($null -ne $transaction) { $transaction.Dispose() }
    $connection.Dispose()
}

$exportedAt = [DateTime]::UtcNow.ToString('o')
$archive = [ordered]@{
    schemaVersion = 1
    sourceDatabase = 'SILKROAD_CERTIFICATION'
    exportedAtUtc = $exportedAt
    tables = $tables
}
$config = [ordered]@{
    schemaVersion = 1
    sourceDatabase = 'SILKROAD_CERTIFICATION'
    exportedAtUtc = $exportedAt
}
$counts = [Collections.Generic.List[object]]::new()
foreach ($definition in $definitions) {
    $activeRows = [Collections.Generic.List[object]]::new()
    foreach ($row in $tables[$definition.Table]) {
        if ($row.nID -le 0) { continue }
        if ($definition.Table -in @('_ServerBody', '_ServerCord') -and $row.Service -ne 1) { continue }
        $item = [ordered]@{}
        foreach ($field in $definition.Fields.GetEnumerator()) {
            if ($null -eq $row.PSObject.Properties[$field.Value]) {
                throw "Required column '$($field.Value)' missing in '$($definition.Table)'."
            }
            $item[$field.Key] = $row.($field.Value)
        }
        $activeRows.Add([pscustomobject]$item)
    }
    $config[$definition.Collection] = $activeRows.ToArray()
    $counts.Add([pscustomobject]@{Table=$definition.Table; Exported=$tables[$definition.Table].Count; Active=$activeRows.Count})
}

function Write-JsonExport($Path, $Value) {
    $json = ConvertTo-Json -InputObject $Value -Depth 20
    [void](ConvertFrom-Json -InputObject $json)
    $temporaryPath = $Path + '.' + [Guid]::NewGuid().ToString('N') + '.tmp'
    try {
        [IO.File]::WriteAllText($temporaryPath, $json + [Environment]::NewLine, [Text.UTF8Encoding]::new($false))
        [IO.File]::Move($temporaryPath, $Path)
    } finally {
        if ([IO.File]::Exists($temporaryPath)) { [IO.File]::Delete($temporaryPath) }
    }
}

Write-JsonExport $tablesPath $archive
Write-JsonExport $configPath $config
$counts | Format-Table -AutoSize
Write-Output "Created $tablesPath"
Write-Output "Created $configPath"
