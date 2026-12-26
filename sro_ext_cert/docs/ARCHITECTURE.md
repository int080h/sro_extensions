# Structure and engineering boundaries

The solution has three application/library projects and two regression harnesses: protocol/editor checks and WPF component checks.

## Core

`src/SroExtCert.Core` targets platform-neutral .NET 10 and does not reference WPF or hosting. It contains:

- Configuration: versioned JSON models and complete topology validation.
- Domain: immutable configuration records, indexed relationships, and separate live status.
- Protocol: payload codecs, handshake state machine, bounded frame assembly, integrity calculations, Bouncy Castle adaptation, and certificate encoding.
- Runtime / Transport: request dispatch and TCP connection lifetime.
- Storage: exclusive ownership, conflict detection, flushed atomic replacement, and backups.
- Editing: section/field metadata, named relationship choices, validated draft edits, redacted review summaries, and safe document commits.
- Monitoring: synchronized, bounded observations and events; immutable UI snapshots; configuration-to-diagram projection; byte-delta sampling; and diagnostic exports that omit database connection settings.

The editor stores a JSON draft separately from the baseline. Applying a form builds and validates a candidate before replacing the draft. Saving obtains the same exclusive lease as the service, verifies the file hash from opening time, writes atomically, and resets the baseline only after success. Unknown metadata remains intact.

## Hosts

`SroExtCert.Service` is the console entry point with host lifetime, CLI options, and daily logging.

`SroExtCert.Desktop` is a native WPF application. It presents guided forms generated from Core's field metadata and hosts the same Core server directly. It has no copied protocol implementation and does not spawn or kill another Cert process. Its own cancellation token controls its listener and connections.

The `Visualization` controls render the topology and metric history without changing the protocol. Transport records accepted/rejected sessions and actual wire bytes; dispatch records successful certificates and parsed state notifications. Reports retain their session/manager source. Disconnecting that source makes derived node/cord health historical. The UI reads copied monitor snapshots rather than reading mutable protocol dictionaries from another thread. Unknown process health is never replaced with a guessed result from a TCP connect.

The Desktop holds an exclusive configuration lease while its service runs. Editing is disabled during this period; stopping drains the transport, releases ownership, and reloads persistent runtime changes.

## Files and builds

`Directory.Build.props` centralizes nullable analysis, warnings-as-errors, version, output, and intermediate paths. Each project's outputs live under `artifacts/bin` and `artifacts/obj`. Publish produces one operator-facing folder at `artifacts/release/win-x64`.

Root build/deploy files forward to `scripts`. Packaging assets are separated from source. Safe example settings live in `config`, private configuration in ignored `config/local`, complete migration exports in ignored `data/migration`, and previous binaries in ignored `artifacts/legacy`.

The deployment script checks for active applications, backs up files, preserves configuration, and validates the result. It does not change the original installation or startup scripts.

## Verification

The Checks executable references Core and uses temporary synthetic files and listeners. Coverage includes protocol interoperability, framing, persistence failures, ownership conflicts, and the editor's apply/review/save semantics. DesktopChecks renders WPF components and exercises a guided edit/review/save/backup flow and service start/stop on a disposable configuration copy. It injects dialog responses at the UI boundary; production dialogs remain interactive.


## Camera and telemetry

The Overview embeds service settings and the graph on one navigation page. A Canvas measures the graph without finite layout constraints. A render-only scale/translation camera transforms the graph; only the viewport clips. This prevents WPF layout clips from slicing cards inside the viewport at large zoom. Camera movement is independent of saved per-card positions.

The transport dispatch lock serializes status requests and read-only machine RPCs with channel receive/send. Body/cord snapshots use 0x6005 once per second. ISROR2015 machine queries use a bounded per-session table of relay tokens (0x6008 / 0xA008, inner 0x6304 / 0xA304). Only running MachineManagers in the certified manager's descendant scope with a reported stable cord are queried, at five-second intervals. Requests expire after ten seconds; disconnected sessions own and release their pending requests. A validated reply produces an immutable sample containing CPU/memory percent quartets and a bounded array of per-core samples. Duplicate or unsolicited tokens cannot update samples. Optional telemetry parse failures are surfaced without dropping certification. Legacy telemetry is disabled.

Monitor snapshots export safe telemetry with source identity and receipt time. The UI marks old reports historical rather than interpreting them as live host/process health. Machine samples describe a host; they are not per-process CPU or memory. No process injection, SQL queries, or native configuration writes are involved.

## Setup transactions

ConfigurationEditor uses EditorSchema reference metadata to rekey a record and cascade declared foreign keys on a cloned document before validation and commit. ConfigurationPlanner builds add-shard and optimization proposals with an original-document snapshot, complete candidate and redacted diff; ApplyPlan refuses stale proposals and commits only a validated candidate. Wizard previews never mutate the editor or disk. New shard server nodes and all source connection endpoints are remapped together; the target farm manager and machine are selected explicitly. Unknown JSON metadata remains intact.

Shard groups in DiagramModel describe explicit membership and names/capacities, while the canvas computes their display bounds from arranged positions. The node Popup anchors to the transformed card without reserving a sidebar column. Plain wheel input zooms the camera. Host health uses a separate live view of immutable monitor snapshots.

## Categorized monitoring

ServiceBoardProjection classifies each node exactly once into infrastructure, per-division shared services, its configured shard, or MachineManager's host panel. ServiceBoardLayout holds separate presentation offsets for category movement; topology positions are unchanged. The board and topology use the same node-selection, camera and popover infrastructure. ProcessTelemetryProtocol uses disjoint relay-token space and per-session pending tables for verified 0x6300 / 0xA300 read-only probes. Timed-out, duplicate and unsolicited replies cannot create fresh measurements. Telemetry sampling preserves absent values as null so the chart draws gaps. Chart modes maintain separate units for counts, throughput, utilization and relay RTT.
