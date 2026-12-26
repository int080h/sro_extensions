# Native status evidence

Read-only analysis of the installed `C:\Joymax_Bins\GlobalManager.exe.i64` on 2026-10-28 (image base `0x1660000`). Addresses apply to this binary only.

- `sub_1725AB0` changes a body state, updates the native UI, and constructs `0x2005` with the body ID and state when changed (or when the local body is being reported).
- `sub_1725BC0` changes a cord state and constructs `0x2005` with cord ID and state.
- `sub_1723F70` sends these notifications through configured notification targets with resolved sessions and additional registered sessions, excluding the originating session.
- `sub_17267A0` constructs notification targets from connected bodies and scope rules. A configured certification parent alone does not establish that every descendant report reaches the root listener.
- `sub_1743E30` handles cord setup. It sends its local body state to a peer and requests selected peer/body/cord states with `0x6005`.
- `sub_1740980` handles a `0x6005` request and replies with selected known body and cord states in `0x2005`.

This verifies native state reporting support and selective routing. It does not establish the complete runtime notification path for every module. The provided screenshot shows one direct GlobalManager session, a body report attributed to node 2, and a stable cord report. Missing child reports must remain unknown; the native GlobalManager window can have more observations than the root Cert receives. Certification success is not proof of completed service startup.

The custom Cert monitor records received `0x2005` states with receipt time and reporter identity. Since v1.6, Cert requests scoped body/cord snapshots with `0x6005` from its directly certified GlobalManager after half a second and every second thereafter. This uses the verified native request handler rather than relying exclusively on notification routing.

## Machine statistics, verified in v1.6

The installed `MachineManager.exe` was analyzed read-only at image base `0x1470000`. Addresses below apply to these installed binaries only.

- GlobalManager `sub_16D4B80` (`OnSMMSG_QUERY_MACHINE_STATS_REQ`) constructs inner request `0x6304` for a running body and relays it. `sub_16D4D60` forwards the resulting native machine statistics to SMC.
- GlobalManager `sub_173BA20` / `sub_173C040` construct `0x6008` with a 32-bit route token, 16-bit destination body ID, 16-bit inner opcode, and inner payload. `sub_173CA80` forwards requests from known cord sessions; the request reaching its destination is dispatched there. `sub_173EE60` restores upstream tokens and forwards `0xA008` replies.
- MachineManager `sub_1472CF0` (`OnFRAMEWORKMSG_QUERY_MACHINE_STATS_REQ`) consumes no query payload and replies with `0xA304`: one-byte success, four 32-bit CPU percentages, four 32-bit memory percentages, a 32-bit processor count, then four 32-bit percentages for each emitted core. The native loop emits at most 32 cores even if the count is larger.
- MachineManager `sub_1478490` populates these cached statistics. Memory is calculated as physical memory in use in percent. `sub_1478670` explicitly labels the CPU quartet `Value / Min / Max / Mean`; per-core rows have the same layout. `-1` denotes unavailable values.
- The framework reply envelope is `0xA008`: one-byte relay result, original 32-bit token, 16-bit inner reply opcode, then inner payload. Token lookup is required before accepting a reply.

The implementation polls this read-only request every five seconds through the existing GlobalManager session, only for in-scope MachineManagers reported Running with a stable cord. It never sends launch/shutdown commands. Statistics are machine-wide, not process-wide. VSRO188 statistics remain disabled because this analysis verifies only the installed ISROR binaries.

## Other findings and limits

GlobalManager `sub_16D2970` (`OnSMMSG_CONCURRENT_USER_STATISTICS_REQ`) packages player statistics for the ServiceManager process. That management path is distinct from Cert's body-state snapshots. Player-count collection is not implemented; it needs its own complete connection/dispatch and field-semantics verification.

The new machine relay and decoder have network regression coverage with synthetic peers. Native telemetry values still need confirmation after deployment against a running MachineManager. This GUI does not read GlobalManager memory or connect directly to descendants. No running server process was modified or stopped during this analysis.

## SMC ServerControl categories and process probes (v1.8)

`C:\Joymax_Bins\SMC\SMPlugins\ServerControl.dll`, image base `0x10000000`, was analyzed read-only. `sub_10011600` constructs Common, Shard and ServerMachine panels. `sub_1000EB80` renders shard metadata and maps service type 0=Operating, 1=Examine, 2=Hidden, other=Unknown. `sub_1000E6B0` renders cord counts, probe RTT, overlap count and the process-reported user count; GatewayServer's count is labeled WaitUserCount. These are separate from process running state.

GlobalManager `sub_16D5760` obtains shard service modes with `select * from _ShardService` through the ServiceManager management process. Cert's state snapshots do not contain these modes or shard-wide/unique player counts. The new Services board explicitly labels these fields not reported / not collected. It does not substitute moduleType or a cached process state for a service mode.

GlobalManager `sub_1741720` handles empty `0x6300` FRAMEWORKMSG_FACULTY_TEST requests and replies `0xA300` with success byte, 32-bit overlap count and signed 32-bit process user count (-1 unavailable). `sub_16D4020` demonstrates the SMC path: elapsed request time followed by the two reported fields. The custom Cert uses the already verified relay envelope, correlates replies to pending per-connection tokens, and measures end-to-end relay RTT with Stopwatch. It sends no launch, shutdown, operate-service, or service-type change request. Probes are limited to in-scope nodes reported pending/running, every five seconds; MachineManager is measured by its separate CPU/RAM request. Relay RTT includes the path from Cert through GlobalManager and is not claimed to equal SMC's direct measurement.

The process probe has synthetic TCP integration checks for decoding, correlation, missing measurements and malformed optional replies. Its native live measurements require confirmation with the installed server processes running. The panel grouping and graph styling are new implementations informed by these behaviors, not copied native UI code.