param([string]$ProjectDirectory = (Join-Path $PSScriptRoot '..\sro_ext_client'))
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath $ProjectDirectory).Path.TrimEnd('\')
[xml]$project = Get-Content -LiteralPath (Join-Path $projectRoot 'ext_client.vcxproj')
[xml]$filters = Get-Content -LiteralPath (Join-Path $projectRoot 'ext_client.vcxproj.filters')
$projectNamespace = New-Object System.Xml.XmlNamespaceManager($project.NameTable)
$projectNamespace.AddNamespace('msb', $project.DocumentElement.NamespaceURI)
$filterNamespace = New-Object System.Xml.XmlNamespaceManager($filters.NameTable)
$filterNamespace.AddNamespace('msb', $filters.DocumentElement.NamespaceURI)
$files = @(Get-ChildItem -LiteralPath (Join-Path $projectRoot '20-Program') -Recurse -File)
$declaredFilters = @($filters.SelectNodes('//msb:Filter[@Include]', $filterNamespace) | ForEach-Object { $_.Include })
if (@($declaredFilters | Group-Object | Where-Object Count -gt 1).Count) { throw 'Duplicate filter folders' }

foreach ($kind in 'ClCompile', 'ClInclude') {
    $items = @($project.SelectNodes("//msb:$kind[@Include]", $projectNamespace) | ForEach-Object { $_.Include })
    if (@($items | Group-Object | Where-Object Count -gt 1).Count) { throw "Duplicate $kind project items" }
    foreach ($item in $items) {
        if (!(Test-Path -LiteralPath (Join-Path $projectRoot $item))) { throw "Missing project item: $item" }
    }
    $listed = @($items | Where-Object { $_ -like '20-Program\*' } | ForEach-Object { $_.ToLowerInvariant() })
    $extensions = if ($kind -eq 'ClCompile') { @('.cpp') } else { @('.hpp', '.h', '.inl') }
    $actual = @($files | Where-Object { $_.Extension -in $extensions } | ForEach-Object {
        $_.FullName.Substring($projectRoot.Length + 1).ToLowerInvariant()
    })
    $difference = @($actual | Where-Object { $_ -notin $listed }) + @($listed | Where-Object { $_ -notin $actual })
    if ($difference.Count) { throw "$kind inventory differs: $($difference -join ', ')" }
    $filterItems = @($filters.SelectNodes("//msb:$kind[@Include]", $filterNamespace) |
        Where-Object { $_.Include -like '20-Program\*' })
    foreach ($item in $filterItems) {
        $expected = Split-Path -Parent $item.Include
        $assigned = $item.SelectSingleNode('msb:Filter', $filterNamespace)
        if (!$assigned -or $assigned.InnerText -ne $expected) {
            throw "Wrong filter folder for $($item.Include): expected $expected"
        }
        if ($assigned.InnerText -notin $declaredFilters) { throw "Undeclared filter folder: $($assigned.InnerText)" }
    }
    $filtered = @($filterItems | ForEach-Object { $_.Include.ToLowerInvariant() })
    if (@($filtered | Group-Object | Where-Object Count -gt 1).Count) { throw "Duplicate $kind filter items" }
    $difference = @($listed | Where-Object { $_ -notin $filtered }) + @($filtered | Where-Object { $_ -notin $listed })
    if ($difference.Count) { throw "$kind filters differ: $($difference -join ', ')" }
    Write-Host "$kind inventory passed: $($listed.Count) first-party files"
}

# These native cleanup callbacks run during startup and must never recurse.
# In particular a default-argument self-call can overflow without C4717 because
# the destroy=false path returns. Check the source even in non-runtime builds.
$macroPath = Join-Path $projectRoot '20-Program\plugins\macro_tools\macro_tools_plugin.cpp'
$mapNavigationPath = Join-Path $projectRoot '20-Program\plugins\map_navigation\map_navigation_plugin.cpp'
if (Test-Path -LiteralPath $mapNavigationPath) {
    $navigationSource = Get-Content -Raw -LiteralPath $mapNavigationPath
    if ($navigationSource -match '\b(walk_each|get_pick_at_point|scan_registry|visible_map)\s*\(') {
        throw 'Map navigation must bind from native map input, never discover through a UI graph or registry scan.'
    }
    if ($navigationSource -notmatch 'if\(!map&&!active&&!right_click\.pending\(\)\) return;') {
        throw 'Map navigation requires the loading-screen idle guard.'
    }
    Write-Host 'PASS map navigation uses native input and stays idle without a recipient'
}
if (Test-Path -LiteralPath $macroPath) {
    $macroSource = Get-Content -Raw -LiteralPath $macroPath
    foreach ($cleanup in 'clear_native_tools', 'clear_region', 'clear_order') {
        $escaped = [regex]::Escape($cleanup)
        $function = [regex]::Match($macroSource, "(?ms)^    auto $escaped\([^\r\n]*? -> void \{(?<body>.*?)^    \}")
        if (!$function.Success) { throw "Missing native cleanup routine: $cleanup" }
        if ($function.Groups['body'].Value -match "\b$escaped\s*\(") {
            throw "Recursive native cleanup: $cleanup (startup stack overflow)"
        }
    }
    Write-Host 'PASS native macro cleanup callbacks do not call themselves'
}
