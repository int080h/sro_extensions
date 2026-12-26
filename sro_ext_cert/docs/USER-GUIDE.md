# Using SRO Cert Manager

## Choose the configuration

Open `sro_ext_cert_manager.exe`. It opens `certification.json` beside the application when present. **Open configuration** selects another file. The path at the top always identifies the file being edited.

Opening a file does not start a server or save changes. If an external Cert is using the file, you can inspect it, but that service must be stopped before saving or starting another instance.

## Overview

Overview combines service settings, the topology, measured metrics and observed events. Expand **Service settings** to change launch overrides or validate the configuration. The graph opens by default and draws the active configuration as server cards and directed links, similar to the native Joymax manager. It works offline as a configuration map. To observe live activity, start Cert from this manager; it cannot attach to the console host or another process.

- **Select a node** to open a popover next to its card without resizing the graph. It shows its module, machine addresses, advertised port, certifier, scope, last report, report source, and related links. The local Cert's actual listen override is shown separately from the configured port.
- **Edit server node / Edit machine** opens the corresponding guided editor. Double-clicking a card also opens its node editor. Editing remains disabled while this Cert runs.
- **Certifiers / Connections** toggles the configured hierarchy and network cords. A solid live certifier link means a direct Cert session was actually observed. Cord colors follow received connection-state reports. Dashed links have not been observed as active.
- **Drag a server card** to arrange it, including while Cert is running. Positions save on drop in `certification.json.layout.json` beside the opened configuration. Escape cancels a drag. **Reset server positions** in the empty-canvas context menu restores automatic placement. Fit adjusts zoom without resetting positions; PNG export includes the arranged layout. Layout save errors appear as a small canvas notice. This sidecar only stores node IDs and coordinates.
- **Find** highlights ID/module/machine/address/shard-name matches; Enter selects the next match. Drag empty background to move the whole view freely. Right-click empty space for Fit, zoom, actual size, link visibility, reset positions, startup order and export. The mouse wheel zooms around the pointer; Home fits all servers, Ctrl+0 sets actual size, and Escape cancels a drag. Arrow keys select nearby cards and Enter opens the selected node editor.
- The **chart selector** switches between actual received/sent KiB/s, direct TCP-session counts (including pending certification), and reported-running node counts (including this local Cert). Samples are retained in memory for approximately two minutes. The first interval establishes a baseline instead of inventing a rate.
- **Observed events** shows up to 1,000 recent connection, certificate, state, rejection, and save events. Filter by severity or selected node. Pause display freezes the view while collection continues; unpause catches up.
- **Probe TCP endpoint** opens and closes one TCP connection and displays reachability and connect time. It does not authenticate to the target, change the displayed operational state, or establish that a module is healthy.
- **Startup order** copies a configuration-derived order with certifiers before their children. It does not launch processes or replace the complete server startup procedure.
- **Export PNG** saves the full diagram with the current layers/highlights. **Save diagnostics** exports safe topology, observations, counters, events, and sampled history; downstream database connection settings are excluded.

Status meaning matters: **Certified** means a certificate was issued and a direct connection exists, not that loading completed. **Running**, **Overloaded**, and **Exited** are received state reports (or this local Cert's own state). **No report** is unknown, not offline. A disconnected reporting manager makes its earlier child reports **stale**; the view does not keep those children green. Reports are event-driven and refreshed with snapshots. The UI updates twice per second; state snapshots overdue by more than five seconds are marked stale. The last report time/source is shown. Player counts are not collected. For the verified ISROR2015 variant, machine CPU, physical memory in use, logical processor count and up to 32 per-core rows are requested through GlobalManager from running MachineManagers with a stable connection. Machine details show the native current/minimum/maximum/mean percentages and report age; they are shared by server nodes on that configured machine. Statistics refresh every five seconds and become historical after disconnection or 15 seconds without a reply. VSRO188 telemetry is disabled pending native format verification.

Native reporting is routed through configured notification targets and connected sessions; the root Cert is not guaranteed to receive every descendant report shown by GlobalManager. A missing child report remains unknown. `0x2005` carries body and cord states; `0x6005` requests selected states. Cert requests current body and cord states from each directly certified GlobalManager after half a second, then every second, using the native `0x6005` request. The query covers that manager and its configured descendants. Replies are attributed to the reporting GlobalManager; missing or unknown states remain unknown. It does not connect directly to descendants or derive their health from certificate issuance.

Monitoring history is in memory and resets for each newly started local Cert session. Export diagnostics to preserve it before restarting. After stopping, the last observations are labeled historical.

## Guided editing

1. Choose a section in the left sidebar.
2. Select an existing record, or choose **Add** / **Duplicate**.
3. Edit the labeled fields. Related records are selected by ID and name, rather than entering unknown numbers.
4. Choose **Apply to draft**. The full configuration is validated immediately. Invalid changes leave the previous draft intact and display the reason.
5. Repeat for other records.
6. Choose **Review & save**, inspect the changes, then **Save configuration**.

IDs are editable while Cert is stopped. Applying an ID change updates every declared reference to that record in this configuration as one validated transaction. A conflicting ID is rejected without partial changes. Node layout positions follow node-ID changes. Update matching IDs in external server launch files before restarting the affected processes. New records receive a free ID which you can change. **Remove** first checks whether the resulting configuration remains valid; referenced records cannot be removed.

**Reset form** restores the selected record from the current draft. Applied draft edits become persistent only after the review/save step. Navigation asks what to do with unapplied form fields; closing asks before discarding an unsaved draft.

## What each section controls

| Section | Use |
| --- | --- |
| Shards | Shard name, player capacity, farm/content membership, and shard/log database connections |
| Machines | Machine names and public/private IPv4 addresses |
| Server nodes | Module, machine, parent certifier, scope, module type, and advertised port |
| Connections | Connecting/listening node and public/private address selection |
| Divisions | Division identity and database connection |
| Farms | Division membership and farm database connection |
| Farm content | Content enabled for a farm |
| Modules | Exact protocol module names; change these only when required by the server |
| Content | Content identifiers shared by farms and shards |

A GlobalManager needs a division; a FarmManager needs a farm; a ShardManager needs a shard. Parent certifiers must form a hierarchy rooted at Certification. The editor checks these rules before accepting a record.

## Database connection dialog

Connection fields open a dialog with server, database, user name, a masked password, and Windows authentication. Existing advanced options are retained. **Clear connection** sets the optional connection to null.

Connection strings are never displayed in record lists, change summaries, or the activity log. They are still stored in local configuration and backups because server modules need them. Do not commit those files.

## Validate and run

The Overview shows the certification hierarchy and record counts. **Validate** checks the current draft without starting a listener.

**Start Cert** starts a service owned by this manager window. Unsaved draft changes must be saved first. Listen IPv4, port, and protocol are launch overrides for this window; they do not rewrite advertised topology or save service preferences. Existing limits and timeout are read from the adjacent `appsettings.json`.

While this window's Cert runs, editing and saving are disabled. **Stop** drains connections and reloads any runtime shard changes from disk before enabling editing again. Closing the running manager asks before stopping its own service. It never stops a separately running Cert process.

Use the Activity log expander to inspect this window's service messages. The console host also writes daily files under `logs`.

## Backups and conflicts

Every successful configuration save backs up the previous file under a sibling `backups` directory. An external file edit or an active service lock blocks saving, preserving your draft. Reload by reopening the file after dealing with the conflict.

To restore a backup, stop Cert, keep a copy of the current JSON, copy the chosen backup over `certification.json`, then reopen and validate it.

The original `C:\Joymax_Bins\START.bat` starts the original Cert. Use the manager to start the custom Cert and start modules separately until deliberately updating your startup script.


The visualizer keeps only service actions and search in its toolbar. View commands are in the context menu (also available with Shift+F10 when the canvas has focus). Background movement changes the camera, while card movement changes saved positions. Automatic refresh never resets a manually moved camera.

## Add a shard

Choose **Add shard** on Overview while Cert is stopped, or use **Add shard / Clone shard** in the Shards section. Select a working template, enter the new name and capacity (500 by default), then choose an existing farm and machine. The suggested shard ID follows the highest current ID; it remains editable. Set a starting port for automatic allocation, skipping occupied public endpoints.

**Preview setup** creates a proposed transaction: a shard record, cloned shard manager/agent/game-server definitions from the template, fresh node/connection IDs, selected farm/division/machine assignments, inherited certifier relationships and remapped internal links. The wizard preserves shared managers and the template's network pattern. Review lists identify the new modules, host, ports and certifier. Database connections are unset by default; use the connection dialogs or explicitly choose to share the template settings.

**Apply setup to draft** leaves the live JSON untouched. **Review & save** creates a backup and saves the full setup. New shard nodes are placed below the current topology, preserving existing positions. This prepares certification configuration; new shard databases, server executables and their external launch settings must be prepared separately.

## Optimize setup

**Optimize setup** previews deterministic consistency improvements: align shard/farm/division membership, bind mismatched shard roles to their existing farm manager, restore missing certifier and shard-role connections, add missing farm-content bindings, and remove exact duplicate links. It preserves IDs, ports, capacities and database settings. Apply the proposal to the draft and review/save it normally. Optimization does not benchmark the host or estimate how many players its hardware can support.

## Shard ownership and host health

The graph groups assigned servers by shard, with its configured name and player limit. Cards identify their shard or shared-service/farm role; certifier connections remain distinct from shard ownership. Search by shard name to highlight its servers. A server's configured shard assignment, rather than its graph position, determines membership.

**Host health** opens a dedicated live table of machine-wide CPU/RAM and per-core statistics with source and report age. These values are not process-specific measurements for the selected AgentServer, DownloadServer or other module. The node popover contains configuration and state details, and a shortcut to Host health.

## Services board and multi-series metrics

The refreshed workspace uses consistent controls and status colors throughout the dashboard and guided editors. Use **Focus view** to hide charts and events temporarily and give the board more space; monitoring continues. In configuration pages, drag the divider between records and the form to adjust their widths. Search accepts names or IDs. Keyboard focus remains visible on buttons and input fields.

Right-click a category panel for its server list, Hide figure, and relevant shard/division editors. Right-click a server for details, editing, endpoint probing and filtered events. Right-click empty space for zoom/layout/export options and Show hidden figures. Hidden figures affect this window only; configuration and monitoring continue unchanged. Native launch/shutdown, start/stop service, and shard service-type entries remain disabled until their management commands are verified; hover them for the reason. Start Cert controls the local certification listener, independently of those native module commands.

Panels keep a clear gap when dragged or restored from a saved arrangement. Overlapping older layouts are repaired automatically. Each division has a frame and a heading that follows its category panels; drag the division heading to move the whole division. Process RTT and workload occupy a separate, aligned row inside the server card. Machine cards keep host measurements in their machine panel.

Overview opens in **Services** mode, inspired by SMC: each configured division has separate Common/shared, Shard and Machine panels. Certification infrastructure stays separate. Shared roles, shard names/capacities, running counts, observed cord counts, native probe data, and host CPU/RAM/core measurements are shown in their relevant category. Drag a panel header (or its server row) to move the whole category; click a server for its anchored popover. Group positions save independently in `certification.json.board-layout.json`. Choose **Topology** to use the connection map and its existing per-node positions. Reset positions affects the currently selected view.

The full-width dark metrics chart has a live colored legend. Click a legend row to hide or restore that line; hover the plot for a timestamp and sampled values. The selector separates server activity counts, network KiB/s, host utilization percentages, and native probe RTT in milliseconds. Missing CPU/RAM/probe measurements remain gaps rather than becoming zero. Activity includes observed direct sessions, running/starting/warning nodes, stable cords and overlap jobs. These are Cert's observed measurements, not the native GlobalManager message-pool chart.

Native read-only probes supply relay RTT, overlap-job count and the process-reported user count. The node popover labels GatewayServer's count as wait users. Per-process counts are not summed into a shard-wide or unique player count. Service type and shard/wait-user totals are explicitly unreported until their separate management source is supported. SMC obtains service type from its management/database path; Operating does not mean that every shard process is running.
