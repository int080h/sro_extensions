# SRO Cert

A Windows manager and standalone certification service with local JSON storage. The original protocol implementation is shared by both applications. Cert requires no SQL connection; the connection settings in topology are passed to downstream Joymax modules.

## Open the manager

Build with `./build.ps1 -Check -Publish`, then open:

`artifacts/release/win-x64/sro_ext_cert_manager.exe`

Use the sidebar to edit shards, machines, nodes, connections, divisions, farms, farm content, modules, and content. Guided forms provide relationship choices and field help. Apply a record to your draft, then **Review & save**. The review masks connection credentials, validates the complete topology, creates a backup, and saves atomically.

The manager opens with a combined Overview and service settings: selectable server cards, certifier/connection layers, measured traffic and session charts, source-aware state reports, filtered events, TCP endpoint probes, and links to guided editors. Unknown and stale observations remain distinct from running or exited states. Status snapshots refresh every second. ISROR2015 MachineManager telemetry adds CPU, physical memory utilization, logical processor counts, and up to 32 per-core sample rows through the native relay; unavailable or historical samples are labeled accordingly. PNG and credential-free diagnostic exports are available.

The manager can start and stop its own Cert instance and display activity. Live monitoring covers the Cert hosted in this window; it does not attach to another process. Player counts and downstream process metrics are not invented. The console executable remains available as `sro_ext_cert.exe`. Run one instance for a given configuration and endpoint. Opening a configuration already used by another service is read-only until that service releases it; the manager does not stop external processes.

[User guide](docs/USER-GUIDE.md) · [Architecture](docs/ARCHITECTURE.md) · [Protocol reference history](docs/REFERENCE.md)

## Project layout

```text
sro_ext_cert/
  SroExtCert.slnx
  Directory.Build.props
  build.ps1 / deploy.ps1       Convenience entry points
  src/
    SroExtCert.Core/           Topology, protocol, validation, editing, persistence
    SroExtCert.Service/        Console host and file logging
    SroExtCert.Desktop/        WPF manager and guided forms
  tests/
    SroExtCert.Checks/         Protocol and editor regression checks
  config/
    appsettings.example.json  Safe service defaults
    local/                    Private working configuration (ignored)
  data/migration/             Complete database exports (ignored)
  scripts/                    Build, deployment, one-time export
  packaging/                  Windows launch scripts
  docs/                       Guides, architecture, provenance, third-party notice
  artifacts/                  All build, publish, and previous-version files (ignored)
```

## Build and deploy

Requires the .NET 10 SDK on Windows.

```powershell
.\build.ps1 -Check -Publish
.\deploy.ps1 -Destination C:\Joymax_Bins\Cert_Custom
```

Publish creates self-contained Windows x64 executables for the manager and console in `artifacts/release/win-x64`. Both read the same `certification.json` beside the executables. Build and deploy preserve existing live JSON. Initial builds seed it from `config/local/certification.json`; copy a valid configuration there when setting up a new checkout.

Deployment refuses to update a running manager or service. It backs up support files, preserves the deployed configuration, validates it, and leaves the original Cert and `START.bat` unchanged. The existing `START.bat` still starts the original Cert until deliberately updated.

The console supports `--help`, `--validate`, `--config`, `--listen`, `--port`, and `--protocol`. The manager's listen controls are per-window launch overrides. Advertised addresses and ports are edited under Machines and Server nodes.

Self-contained releases must be republished to receive .NET runtime security updates.

## Export and compatibility checks

```powershell
.\scripts\export-certification.ps1 -OutputDirectory C:\private\new-cert-export
dotnet run --project .\tests\SroExtCert.Checks\SroExtCert.Checks.csproj -c Release
dotnet run --project .\tests\SroExtCert.Checks\SroExtCert.Checks.csproj -c Release -- --baseline C:\path\certification.json 32000
```

Run the one-time exporter in Windows PowerShell 5.1. It reads existing Cert credentials privately, uses a consistent database read, and refuses to overwrite exports. It creates a complete table archive and normalized active configuration. SQL access is confined to this tool.

Compatibility comparison submits read-only certificate requests. Regression checks use synthetic configurations and temporary listeners; they never submit updates to production. Real server startup remains the final integration check for a new installation.


The Overview includes shard ownership groups, a plain-wheel camera and anchored node popovers. Add shard builds a reviewable setup with automatic role/connection cloning and free IDs/ports. Existing ID edits cascade references atomically. Optimize setup repairs scope/link consistency through a previewed draft transaction. Host health is presented separately from per-server state.
