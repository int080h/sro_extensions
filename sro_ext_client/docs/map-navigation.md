# Map destination travel

The user's subsequent gate-45 log confirms landing, continuation and final arrival
with the reconciliation change. Native systems research and coverage limits are
indexed in [native-world-systems.md](native-world-systems.md).

## Open-set and duplicate-query optimization (2026-10-16)

The subsequent supplied runtime log reached the end of a 600m journey. Most
continuations completed in 110..391ms, with one no-progress recovery whose fine
search completed in 485ms. This validates that run, not every obstacle case.

Planner selection now uses a fixed-capacity indexed binary min-heap instead of
scanning all 1089 slots at every expansion. Node heuristics are computed once
on first insertion; decreases of path cost update that node in place. Equal
scores retain the former ascending-index tie order. Storage stays bounded to
the grid size, with no duplicate open-set entries or per-node allocation.

Native collision rejection can now be reused for at most 100ms when both directed
endpoints remain within two game units. Only negative results are retained, in a
bounded twelve-entry ring. Successful paths and navigation cell pointers are never
cached across ticks. Journey cancellation and world/UI clearing invalidate this
ring. Existing fifteen-second failed-command avoidance is a separate mechanism.

For movement submission, lookahead captures the endpoint of its successful native
segment test in a local value. Later failed probes do not overwrite it. The chosen
command uses that already-checked endpoint, eliminating the subsequent duplicate
cell resolution. No endpoint/cell handle survives this movement call. Segment
range and busy-state rejection also run before cell resolution.

Plan diagnostics add `open_comparisons` and cumulative journey
`cached_rejections`. The existing `queries` still counts planner callback attempts;
it does not become a count of actual native calls after the negative cache.

All eight offline scenario records preserve their preceding path lengths, command
proxies, search counts and collision-callback counts exactly. Heap comparisons range
from 52 to 688 on the detour cases rather than a 1089-slot scan per expansion.
These are operation counts, not measured in-game timing improvements.
Snapshot: tools/navigation/planner-study-optimized-results.json.
Validation/deployment log: Output/map-navigation-open-set-check.log.

Regression checks cover resumable heap ordering, resetting between searches,
comparison bounds, short rejection expiry across tick wrap, endpoint tolerance
and directed approaches. The remaining native movement stall is not claimed
fixed by these optimizations; more runtime endpoint/clearance evidence is needed.

## Bounded smooth-search implementation (2026-10-16)

The obstacle study is now implemented in the local planner/follower. Searches
resume between individual neighbour checks rather than expanding one entire node
every 100ms. A search slice is eligible every 16ms and allows at most four segment
tests; it yields before another test once two milliseconds of work have elapsed.
This bounds planner work between native calls, not a hard frame-time guarantee:
native resolution/collision calls cannot be preempted and guide/follower work is
separate. Existing traversal limits, slow-call stopping and flight records remain.

Fine search now has a 33x33 grid and coarse search uses its central 17x17 area.
Both retain an 800-unit half-width and the normal 500-unit useful frontier.
Fine search allows 192 expansions; coarse search retains 96. A coarse search
requests early refinement after at least 24 expansions if useful progress is
below 150 units and at least one third of its segment tests were rejected.
This avoids always choosing a fine grid or exhausting every blocked coarse search.

The follower preserves its ordinary two-successor corner checks, then uses any
remaining allowance (three shortcut probes total) for a farther checked point,
up to eight waypoints ahead and less than 350 units away. Checked chords are not
queried a second time before sending. An overshot issued target can advance only
within the existing 60-unit corridor and after checking the next segment; final
arrival still uses the strict 25-unit radius.

Recovery retains a route suffix only when a fresh native check from the live actor
can reach a later waypoint. Otherwise it rebuilds from the actual position as
before. Lookahead starts earlier for higher observed speed, with a 600..1000-unit
threshold. Teleport continuation, Stop/Escape, identity guards and collision masks
are unchanged. New plan-completion diagnostics report resolution, continuation,
success/refinement, expansions, queries and elapsed time.

Regression checks cover query/deadline interruption, resuming pending neighbours,
early refinement, fine-grid world coverage, overshot targets and blocked shortcut
candidates. The standalone study compiles the real planner and includes eight
synthetic scenarios; seven reachable cases complete and an enclosed start fails.
Improved results are in tools/navigation/planner-study-improved-results.json.
The narrow-opening scheduling proxy falls from 20000ms to 480ms with fewer query
callbacks (410 to 117). These are offline scheduling totals without native-call
cost or overlapping movement, not measured in-game travel times.

Build/check/deployment log: Output/map-navigation-smooth-search-final-check.log.
The user's roadblock still needs an in-game comparison after restarting the client.

## Reconcile short-transfer landing before refusal (2026-10-16)

The user observed displacement followed by a stop. The main-PC ext_client.log
shows NPC 26/ref 2034 to gate 44, then B05A refusal 0001 after 125ms and immediate
itinerary disposal. No world-reset event was logged. The fixed native-call trace
only establishes that 915A20 returned, not whether the transfer completed.

Rechecked 97B690 registration and 98FDA0: B05A status 2 is indeed an error with
a two-byte code; it contains no NPC/gate identity. Error 0001 semantics and the
server's reason for returning it remain unknown. Native 34B5 handling at 97B100
is still observed without replacing its 34B6 handshake.

The assistant now checks actual landing before making refusal terminal. Without
a reset event it requires a ready character, a position within 150 game units of
the catalog landing, sufficient displacement from the origin, the existing
300ms settling interval and the same character identity. This also supports
in-place short transfers which do not recreate the world. The remaining itinerary
and final destination are preserved. No movement command is sent while waiting.

A refusal without matching landing waits at most five seconds before stopping.
An observed loading/reset cycle uses the existing 45-second overall transfer
timeout. This does not blindly accept error replies or retry rejected requests.
Transfer diagnostics include NPC/gate, response bytes/status, elapsed time,
displacement, landing gap and whether a confirmed landing followed a refusal.

Offline regression checks cover short transfers without reset, unchanged origins,
wrong landings, loading, refusal grace and nonfinite coordinates. Full runtime
continuation still needs verification after restarting with the rebuilt DLL.
Validation/deployment log: Output/map-navigation-landing-reconcile-check.log.

## NPC interaction before transfer (2026-10-16)

The latest report ends with `transfer ended rejected=1 error=0001 elapsed=125`.
That is a server refusal, not a confirmed landing. The precise meaning of 0001
has not been established. The selected soldier link is present in teleportlink.txt.

Native 878EA0 sends NPC selection 7045. Handler 99C7A0 processes B045, whose
successful prefix contains the selected NPC UID. Travel now requests selection,
waits for an acknowledgement of that exact UID and a 100ms settling interval,
then calls native teleport helper 915A20. Selection refusal or a five-second
timeout stops the request. An already visible native NPC dialog for the same UID
can be reused: 883230 obtains that dialog, +61 is its visibility byte, and +7CC
stores its selected UID. No movement-stop command is sent between accepted
selection and teleport. Native handlers continue to receive these packets.

On server refusal, the original destination pane is restored only if its map,
HUD and character identities still match. It retains the destination and shows
the error instead of looking like a completed trip. There is no automatic retry.

NPC approach planning now accepts a collision-checked standing point 100 game
units from the NPC centre. The lookahead recognises that approach as complete
instead of repeatedly extending towards occupied NPC geometry. This is a chosen
approach distance, not a decoded server interaction limit; selection acknowledgement
still authorizes interaction. Ordinary destination goals retain their exact endpoint.

Reviewed textdata includes teleportdata.txt (landing positions), npcpos.txt
(different NPC spawn positions), teleportlink.txt (directed transfer links), and
pathpointdata.txt (authored tutorial routes). These tables do not supply obstacle
geometry or prove global walking connectivity; those require navmesh information.

Release and all 31 check groups pass, including selection UID matching, truncated
responses, refusal, timeout and collision-checked NPC approaches. Normal deployment
verified both configured game folders. Log: Output/map-navigation-npc-session-final-check.log.
Full journey continuation and movement smoothness still require in-game testing.

## Transfer identity guard correction (2026-10-16)

The new report selects NPC ref 2035 / gate 44, then prints "Character
unavailable" before 915A20 is called. This is the pre-request identity guard,
not a route/collision rejection or teleport-server error.

The previous continuation change required the CICUser string at +8C8. That
field may be empty. Native B23670 assigns the base character name at +110,
and B3DBF0 uses that base name when removing the character from the name registry.
B3DCE0 separately returns +8C8. Transfer identity now prefers the base name and
uses +8C8 only as fallback, copying bounded MSVC9 string headers/data through safe
reads. Tests reproduce a populated base name with an empty separate name and
ensure an alias does not override a populated stable base name.

The copied world registry remains the preferred runtime-UID source. When the
local actor is absent from that snapshot, native B24100 confirms its own +30
field is the entity-manager UID; this verified field is the local-player fallback.
No +10 identity assumption was reintroduced. Missing UID and missing name now
have distinct messages and a diagnostic containing UID and name length.

## Short soldier-hop continuation (2026-10-16)

The reported trace has a soldier origin at region 60A8, X 964.936, Z 1806.674.
Client teleportdata gate 44 lands at 61A8, X 983, Z 77, approximately 191 units
away. The old arrival rule accepted any position within 800 units of landing,
including that pre-teleport origin. It could consume the next leg before the
world reset and then lose active movement when loading cleared world objects.
This is a confirmed premature-completion path; the supplied trace does not prove
the exact runtime ordering of the report.

Continuation now observes native server packet 34B5 (97B100 -> 979500 world
reset), requires ready navigation and actual displacement to the expected area,
then allows 300ms for post-load activation. A nearby origin alone cannot finish
a transfer. Same-location hops additionally require an observed loading cycle.
The packet and native 34B6 handshake are not consumed or duplicated.

Character-name snapshots survive recreation; a changed runtime registry UID is
logged rather than silently cancelling the same character's trip. An actual
character-name change still cancels. Final destination and remaining transfer
indices persist across each hop; logs now show reset, landing and continuation
separately, plus server rejection codes/timeouts. Offline tests reproduce the
exact soldier origin/landing overlap, fast hops, loading and unrelated landings.

## Obstacle recovery (2026-10-16)

The reported "Travel stopped: route blocked" is the follower's retry limit,
not a native global-unreachable result. Previously both a stalled command and
an immediate collision rejection restarted the same coarse search, without
remembering the failed approach. Retry counts reset at waypoint changes rather
than demonstrated movement.

Rechecked 49A390: the native macro passes player +74 directly as the source
navigation position. CCB1B0 consumes its cell and instance context. Live source
checks now preserve that position instead of resolving the same XYZ afresh;
arbitrary search nodes still resolve normally. CC0520/CC0680 inspect object and
terrain collisions and may mutate endpoints; rejected/partial paths are not
sent as if they were clear. Native traversal limit 32 remains in force.

Recovery remembers up to twelve failed directed approaches for fifteen seconds,
starts a finer 50-unit search immediately, and retains lateral/reverse escape
options. New journeys and world changes clear those records. Four recovery
attempts are allowed without 100 units of meaningful movement; progress resets
that count. The planner still yields between native query batches. Logs now
identify the recovery reason (native rejection vs no movement) and rate-limit
collision result flags plus endpoint displacement independently of query-entry
logs. Tests cover expired/directional avoidance, a stalled direct command, narrow
passages and an enclosure requiring initial travel away from the goal.

This is still a bounded local search. It cannot guarantee navigation around all
obstacles, substitute for global navmesh connectivity, or establish the cause of
the user's specific three-line report without runtime query results.

## Native routing and teleport audit (2026-10-16)

Rechecked against the v234 sro_client.exe IDB, including assembly where the
decompiler hides this adjustments. These findings distinguish native behavior
from the map assistant's own routing policy:

| Area | Native evidence | Consequence |
| --- | --- | --- |
| Collision workload | CCB1B0 at CCB256 copies optional argument 5 into manager +110; null selects 7FFFFFFF. CC0680 at CC0AC0 checks/decrements the counter and returns 20h on exhaustion. | Supply 32 rather than null; reject 20h in addition to 10000001h. This bounds this traversal path, not every internal native loop or wall-clock duration. |
| NPC identity | B24030 resolves registry 1199120 by key, then returns node +10 value. 7E4940 supplies the dialog's saved target UID to 915A20. | Use the world registry key as NPC UID. Comparing object +10 with that key incorrectly rejected valid NPCs. The same object +10 assumption was removed from pre/post-transfer character identity. |
| Request | 915A20 at 915ABC/915ACC/915AE4 writes u32 target UID, u8 type 2, u32 destination gate to 705A. 7E2448 uses this exact flow. | Existing request encoding/calling convention is correct. Type 1 and type 5 are separate native flows; do not reinterpret every gate as type 2. |
| Response | 98FDA0 reads a status byte, then u16 error when status is 2. | Existing rejection detection is valid, but capture the error separately when debugging server refusal. |
| Catalog | A740A0 accesses GlobalDataManager +434; A74100 accesses +440; AC4570 returns link +8 payload. | Existing catalog offsets agree with native lookup. Catalog presence alone does not prove eligibility or a walkable approach. |
| Eligibility/price | 7DB2C0 filters content at link payload +50 against byte_1151CF8, handles tomb counters, and computes prices with 7DA490. 7E18E0 case 10 performs further target/region restrictions before request. | Our type-1 level interpretation, flags/category filter and base-fee estimate are incomplete policy approximations, not fully reversed native eligibility. Do not claim every portal works. |
| Tutorial trail | 6CE580 chooses PATH_TUTORIAL_2011_* names; C15D40 reads region/XYZ records from client-contained textdata/pathpointdata.txt. C180B0 creates markers along supplied straight segments. | Reusing native artwork does not provide arbitrary global pathfinding. The assistant still uses its own local grid. |
| Native movement | B50BF0 updates a native command and calls B508C0; B508C0 can suppress an unchanged/zero-distance command. | Keep progress-based following and the separate B50690 Stop path; sending a command does not imply a full native route search. |

The transfer graph's walking edges still use straight distance and an approximate
Huang He bank classifier. They can claim connectivity through walls or water and
do not represent the native navmesh topology. Local collision validation is still
needed, and a global mesh-connectivity planner remains separate unfinished work.
The previous hang cannot be assigned to a function without the new flight record
or a hang dump. A finite terrain budget is a verified use of the native API,
not confirmation that the earlier hang's stack was in that loop.

## Continuous local following (2026-10-16)

The follower now plans the next local section from the existing frontier while
continuing to follow the current validated route. Completed continuations append
at that frontier without resetting the live movement command. Passed points are
pruned before lookahead so route storage stays bounded on long journeys. Failed
continuations leave the current route intact, then retry from the actual position.
Initial and continuation searches try a 50-unit grid after a failed 100-unit search;
each search retains the 96-expansion bound and one node per 100ms scheduling.
Nearby destinations within 300 units receive a direct collision check first.

The old unconditional four-second command timeout is replaced by actual progress:
commands are left alone while position samples advance, and stalled movement is
eligible for replanning after two seconds (with a 500ms command grace period).
Initial planning no longer consumes the movement-stall deadline. Collision checks,
local query radius, Stop/Escape and the separate hang trace remain in place.
Regression checks cover uninterrupted healthy-command timing, timer wrap, joined
frontiers, direct nearby paths and a narrow gap missed by the coarse grid.
This remains bounded local navigation, not a complete global navmesh search; large
detours can still exhaust the search. The earlier native hang is not proven fixed.

## Hang flight record (2026-10-15)

The supplied runtime log confirms completed short/medium walking journeys,
then a freeze during an 84.2m walk with zero transfers. The final rate-limited
cell-query message does not identify the blocked function. Do not treat it as
proof of a resolver or collision defect.

ext_client.navigation.trace.log in the client's working directory now stores
a fixed 768-byte record independently of console/logger locks: native stage,
thread, tick, sequence and input positions, followed by a matching return
sequence and elapsed time. Calls cover cell resolution, collision, movement,
Stop, teleport, guide creation/relocation/removal and head model positioning.
The return slot is cleared before each call. A missing matching return identifies
the outstanding instrumented call; a matching return means the stall occurred
after that call. Copy this file while frozen, before restarting (startup replaces
it). A Task Manager hang dump is still needed to locate the actual blocked stack.
This adds diagnostics; it is not a verified fix for the reported hang.

## Nearby route correction (2026-10-14)

The loaded-region guard now reads the tree head at CRegionManagerBody +18.
CCF6A0 at CCF71F adds 8 to this before calling CCECF0, whose tree head is +10
relative to the embedded object. Reading the outer object at +10 rejected
loaded cells before any native query. Bounded lookup tests cover the correct
offset, absent regions and cyclic trees. Destinations within 1200 units use
collision-checked local walking instead of the approximate ferry-bank classifier.
Route logs include distance, transfer count and the first transfer approach;
missing loaded regions are also logged.

## Live transfer graph and navigation workload guards (2026-10-14)

Transfer routing now copies the client's loaded GlobalDataManager catalog using
bounded safe reads: CTeleportData map at 117EE20+434, CTeleportLink map at +440,
NPC position map at +4B0. A98A60 cases 12/13 and the A9AD52 instruction verify
the catalog offsets. AC4090 defines gate ID +8, NPC reference +28, signed region
+48, integer XYZ +4C/+50/+54. AC44D0 defines link source/destination +8/+C,
fee +10, flags +14/+18, five condition types +1C, lows +30, highs +44, category
+58. AC9820 verifies that native NPC position entries contain the 24-byte position
at +8. No native file loader is invoked and no loose resource is required.

Public category-1 links with no special flags, outdoor endpoints and an
identifiable NPC/gate are considered. Unconditional links and satisfied type-1
level ranges are admitted. Unknown conditions with nonzero parameters fail closed.
Instanced/dungeon regions, quest-only/item-gated links and zero-NPC scripted
entrances remain unsupported; this is not complete support for every portal.
The live catalog supports standard city gates, ferry, ship and tunnel links
instead of only the four hard-coded Huang He links. Catalog read failure retains
the previous verified links rather than inventing a transfer.

Bounded Dijkstra builds an ordered itinerary of up to twelve transfers, considering
walking distance, per-transfer overhead and published gold fees. Walking links
are limited to 30,000 units and reject a Huang He bank crossing. These walking
connections are geographic estimates, not a verified global navmesh route;
the local collision planner validates walking execution. Each transfer uses
the verified 915A20 request function, checks its own published fee, identifies
the live NPC and approaches its actual position if the catalog point differs.
The remaining itinerary survives loading as copied indices/value data. Reopened
map controls restore only after the same character reaches the expected landing.

For the reported long-distance freeze, planning was reduced from four nodes per
50ms to one per 100ms. Completion of planning yields before sending movement;
waypoint advance/smoothing each examine at most two extra segments. Destination
head height checks run every 250ms instead of every tick. Queries are limited to
1,200 units from the character and collision segments to 350 units. The loaded
region tree is validated by at most 64 read-only steps before CCF6A0:
CCE030/CCECF0 verify embedded-manager head +10 (outer manager +18), node
nil +21, key +C and body +14. CCF6A0 supplies the embedded manager at +8.
CCECF0 is a lookup, not a native map loader.

Queries completing slower than 50ms halt subsequent travel queries; this is not
a preemptive timeout and cannot interrupt a native call that never returns.
Rate-limited cell-query and collision-query begin logs identify the last entry
point for further hang investigation. The exact reported hang remains unconfirmed
without a stack/dump. Runtime testing is required for both hang behavior and
transfer approval/loading. Tests cover multi-stop ordering, unnecessary-transfer
avoidance, disconnected destinations and level/unknown-condition rejection.
Validation/deployment log: Output/map-navigation-transfer-graph-final-check.log.

## Compact panel and Huang He ferries (2026-10-14)

Panel width is 260 instead of 320; status text uses shorter display wording while
logs retain full messages. Go/Stop and all information remain in the docked panel.

Supported ferry routes come from the client-contained teleportdata.txt,
teleportlink.txt and npcpos.txt. NPC refs 2011/2056 connect gates 3/4, and
2119/2120 connect gates 9/6; all four directed links cost 500 gold. Source
navigation uses NPC spawn coordinates, not teleport landing coordinates.
The table is compiled into the DLL; no loose file is loaded by the game.
Selection is scoped to the Jangan/Donwhang area and classifies the bank by the
nearest of the four ferry endpoints, then minimizes walking distance on each
side. This is a local bank heuristic, not a global teleport/navmesh graph.
City gates, other continents, dungeons, ships and tunnel transfers are not enabled.

Native ferry dialog 7E241D checks its enabled state and invokes 915A20 with
NPC UID, destination gate ID and type 2. 915A20 is stdcall/RET 0C and builds
705A as u32 UID + u8 type + u32 gate. It applies the normal client throttle,
native loading state and send path. 98FDA0 handles B05A; result byte 2 is rejection.
97B100 handles 34B5 and the native teleport-ready handshake, which is left intact.

Travel walks to within 150 units of the selected boatman, finds the exact live
NPC ref within 200 units using bounded safe copies of the world GID tree (2048
node maximum), checks 500 gold and native loading manager readiness, and invokes
the native teleport call once. Owned UI and scene entities are removed before
loading. A value-only transfer record keeps the final goal, expected landing,
character UID and request time. Loading ticks do not invoke native navigation or
UI. The same character must appear within 800 units of the expected landing
before the final walking leg resumes. Rejection, Escape, plugin disable,
different character and a 45-second deadline cancel resumption; no request retry
can repeatedly charge gold. A reopened map attaches from its cached hover
recipient and restores the docked panel/marker.

Offline checks cover both ferry pairs, reverse travel, same-bank travel and
unrelated-continent rejection. Full ferry interaction, server approval and
loading/resume still require the user's in-game test. Logs:
Output/map-navigation-ferry-check.log and Output/map-navigation-ferry-final.log.

## Destination controls (2026-10-14)

Stop and travel status now belong to the docked Destination window, not the map.
The window is 320x174, with distance, ETA, status and bottom actions. Stop occupies
the bottom action area while travelling. Selecting a replacement destination
shows Go and Stop alongside one another. Stop, arrival and failure keep the status
visible in the panel until dismissed; Close dismisses the panel and stops active
travel. Child controls are destroyed with their owning window, avoiding a second
destroy after recursive parent removal. Build/deployment log:
Output/map-navigation-destination-controls-build.log.

## Docked active guidance and animated selection (2026-10-13)

The destination panel is owned by the HUD and docks 8 pixels to the map's right,
following map movement/resizing. If the screen has no room on the right it uses
the left side. It remains visible while travel is active; its action becomes Stop.
The panel's Close stops active travel, or dismisses an idle preview. Idle outside
clicks dismiss the preview and clear its marker. Active map clicks do not dismiss
the panel. Closing the map hides the panel until the map reopens, while travel
continues. Information uses the active destination rather than stale preview data.

wmap_sign_location.ddj was verified locally as a 432x36 horizontal atlas: twelve
36x36 animation frames. The marker now selects one frame with UVs, advancing each
80ms, instead of squeezing the full strip into one bitmap. Marker projection still
tracks map panning. Preview lifetime is tied to the panel; active destination
lifetime is tied to travel. cif_builder::set_image_uv validates UV bounds and uses
the same 72FCC0 eight-coordinate setter as ordinary native control creation.

Following advances intermediate waypoints within 60 units only if the segment to
the next waypoint passes a fresh native edge check; final arrival remains 25 units.
It can issue the next movement command in the same tick rather than inserting a
tick pause at each waypoint. Native arrow review confirms the +40 navigation call
in C180B0 is CC9410 (region-coordinate normalization), not a terrain-height sampler;
it is not called as a guessed height API. Marker entities continue using the
verified native creation and relocation functions described below.
Validation log: Output/map-navigation-docked-guidance-check.log.

## Native menu design preference (user requested 2026-10-13)

Use actual native window chrome and com_windowclose.ddj, never a text X button.
Center the window caption. Use the standard background body tile, with no extra
stacked panel/frame that changes alpha or lets map art bleed through content.
Use the label Est. Arrival:. Show the native wmap_sign_location.ddj at the selected
map point. Reproject its stored world coordinate each tick so it follows map
panning and resizing; hide it outside the image viewport. The destination popup
now uses cif_builder::window (CIFMainFrame) and its tracked caption/close controls.
Build/check/deployment log: Output/map-navigation-native-menu-marker-check.log.

## Extended visible trail (2026-10-13)

The guide horizon is now 2400 world units (240m), with up to 24 ground markers
spaced 100 units (10m) apart, beginning 45 units ahead. The destination head uses
its own slot after all ground markers and may appear anywhere within that horizon
if its navigation cell is loaded. These limits replace the earlier eight-marker,
60m configuration documented below.

The movement planner still produces local frontiers. Visual guidance extends
the current route's frontier toward the destination in steps of at most 300
units, checking each segment through native navigation. It stops at the first
blocked/unavailable segment. At most eight extension checks run, one per 50ms.
Existing markers remain while this lookahead is prepared; the next refresh waits
for marker placement to finish, so faster movement cannot continually restart the
queue before the distant markers and destination head are placed. This does not
claim to solve a global route through a distant blocked area.

Offline tests cover the expanded horizon/count, spacing across route corners,
orientation and completed routes. Log: Output/map-navigation-long-trail-check.log.

## Current implementation

Map Navigation binds from native map input or the engine's cached control under
the cursor on an actual right click. There is no UI-tree or registry discovery,
custom hit-test call, or map refresh call. A maximum of 16 parent pointers are
copied from the cached recipient; no child collections are traversed.

Open the world map, move the cursor over the map image, right-click and release,
then select Go to destination. Stop/Escape cancel travel. Auto-Hunt must be off.
The map can be closed while travel continues. The next opening retains Stop.

The previous implementation's `covered=1` rejection and loading-time recursive
discovery are removed. The reported freeze's exact stack was unavailable; this
rewrite removes those paths rather than claiming that the stack was confirmed.

## Native input and lifecycle

- Classic CIFWorldMap mouse handler: `77AE80`.
- Current CNIFWorldMap mouse handler: `6C60D0`.
- Both receive ECX=this and one stack message pointer, returning a char with
  RET 4. Assembly was checked before binding. The adapters use fastcall
  ECX/EDX forwarding with one stack argument, preserve the original return,
  and call the original handler before observing it.
- Native message code is at +4; client X/Y are at +14/+18. Mouse move supplies
  the exact native map recipient. Native right events are recognized too.
- Actual HWND right messages preserve fast down/up clicks between UI ticks.
  Down/up must identify the same map. The cached recipient path also supports
  CNIFWorldMapView, whose render panel uses the generic 406610 dispatcher and
  has no custom right-click handler. The older handlers alone cannot observe it.
  Every window right release logs focus/enabled state and a bounded static-RTTI
  parent trace, even when no supported map is found.
- The observation contains window pointer, native unique ID, vtable, player,
  HUD, and coordinates. Those identities are checked before creating controls.
- Input adapters only copy small records. They never create controls, scan a
  tree, invoke navigation, or mutate native map state.
- Controls are created on the UI tick after input dispatch. Until a map receives
  input, the feature returns before native HUD/map work. A click without any
  native recipient also returns without starting discovery.
- Hook installation/uninstallation belongs to core engine hooks. Both map hooks
  are removed before CIF builder teardown and the existing hook-call drain/DLL
  unload. A failed unpatch propagates to the core's unload protection.
- Process-change/shutdown events drop observations; player/HUD/nav-manager
  replacement and window unique-ID changes invalidate pending work.

Native layouts are isolated:

| Field | CIFWorldMap | CNIFWorldMap |
| --- | --- | --- |
| Primary vtable | FFB564 | FEDC0C |
| Viewport rectangle | 9804 | A34C |
| Image origin X/Y | 95F8 / 95FC | A140 / A144 |
| Map scale X/Z | 9824 / 9828 | A36C / A370 |
| Minimum simple X | 9814 | A35C |
| Maximum simple Z | 9820 | A368 |
| Map metadata pointer | 9848 | A394 |
| Map ID | 7D8 | 7B4 |
| Map type | 97FC | A344 |

CNIFFortressMapFrame vtable FDBB14 inherits CNIFWorldMap's layout.
Its wrapper 5D72B0 calls 6C60D0; only supported outdoor map modes are admitted.

### Renewal WorldMapView (IDA verified 2026-10-13)

CNIFWorldMapView primary vtable FEEF34, constructor 6E6630, has render panel
at +7C0 (6E5310 resource ID 1). Render panel vtable FEEE0C uses generic mouse
dispatcher 406610; right-down/up entries are empty 40A5B0/40A5A0. This explains
why the two older map hooks provide no observations on this implementation.

Controller global 1179638 has vtable FEF7C4 (6FABF0). Its embedded viewer starts
at +18. 6E5280 writes screen LTRB into controller+20. Outdoor mode byte is +30,
metadata pointer +34, map ID +38, minimum simple X/Z +68/+74, scales +78/+7C,
and pan +80/+84. Metadata image height is +50. 6FD470 projects world coordinates
into map pixels; 6FCD80 adds viewport origin and integer-truncated pan. The
read-only inverse uses these fields, without calling a viewer method or walking
its collections. Dungeon modes are rejected.

## Coordinate conversion

The conversion is read-only and follows native location placement in 6C60D0.
ABC090 returns metadata+4; native map height at returned+50 is metadata+54.

```text
globalX = ((screenX - originX) * scaleX + minimumSimpleX) * 10 + 135 * 1920
globalZ = (maximumSimpleZ - (screenY - originY - mapHeight) * scaleZ) * 10 + 92 * 1920
regionX = floor(globalX / 1920)
regionZ = floor(globalZ / 1920)
regionID = regionX | (regionZ << 8)
localX = globalX - regionX * 1920
localZ = globalZ - regionZ * 1920
```

This uses native image panning, map dimensions, and scale directly. It does not
depend on a potentially stale player marker and does not call 6B0210/772140 to
refresh it. Finite scales, viewport containment, map dimensions, map type, and
outdoor region bounds are checked. Dungeon conversion is separate and rejected.
Native location placement sends 7539; it is not used as a travel request.

## Movement and routing

CCF6A0 resolves navigation cells/height; CCB1B0 checks mutable segments.
The 24-byte position consists of cell pointer, instance pointer, padded region,
X, height Y, and Z. Results matching 10000021 or changing the requested endpoint
by more than 5 units are rejected.

B50BF0 dispatches native movement with ECX=CGInterface+6B0 and region/XYZ
pointers on the stack (RET 8, assembly checked). Stop/planning pause uses B50690
with the same arguments, through native B50390 actor checks. This avoids ordinary
movement's zero-distance suppression. No synthetic position/teleport packets
or loose map files are used.

Incremental local A* uses a 17x17 grid with 100-unit steps, eight neighbors,
96 expansions per plan, and one node every 100 ms (up to nine checked edges per
search step). Failed searches retry at 50-unit spacing. Remote goals are approached
through overlapping local frontier planning while following the existing route.
Following smooths only freshly checked segments shorter than 350 units.
No cell pointers are stored across ticks.

Travel stops after 10 seconds without 15 units of progress, repeated blocked
waypoints, unavailable/dead character, Auto-Hunt, manual movement, Escape, or
identity changes. Standard outdoor NPC transfers use the copied transfer graph;
dungeon routes and a global navmesh graph are not implemented. Narrow passages and large concave barriers may be reported
as unreachable rather than forcing movement.

## Native tutorial guidance (2026-10-13)

The quest arrows are client scene entities rather than map/UI textures.
CQuestPathAssistant (vtable FEE438, ctor 6CE4A0) selects tutorial routes in
6CE580, then 6CE7B0 activates C18D80 with the quest ID and route name.
C15D40 reads packaged textdata/pathpointdata.txt, including the European
PATH_TUTORIAL_2011_EU_2_1 / EU_2_2 routes. These are authored quest routes,
not a general obstacle path finder. C180B0 samples them to create a trail.

Native creation helper C17000 is stdcall(string*, position*, float yaw),
verified in assembly to return with RET 0C. Position is the same 24-byte
cell/instance/region/padded XYZ structure. It creates via g_CEntityManager
(13BAE08), sets region/position/yaw, loads the BSR, and starts its animation.
6CE900 uses res/etc/tuto_arrow_way.bsr; 6CEA10 uses tuto_arrow_head.bsr;
C18D80 defaults to tuto_waypoint.bsr for trail entities. All resources are
already inside the client archive. 6CE0A0 confirms entity removal uses
D5C970(manager, entity), with ECX=manager and one stack argument.

Travel reuses C17000 and these three resources with separately tracked
entities; it never changes quest selection or the quest renderer's route/map.
The first sample is the ground pointer, following samples are chevrons, and
the final destination gets a head arrow only when within the local horizon
and its native navigation cell resolves. Markers start 45 units ahead, use
75-unit spacing, follow the planned polyline corners, and cover up to 600
units. There are at most eight ground entities plus one head; at most one
is created per 50ms. After moving 60 units, refresh is limited to once per
1.5 seconds. Stop, arrival, and replanning remove owned markers. Process/world
replacement drops old handles; removal checks manager identity, entity ID,
vtable and removal flag before calling the native manager.

Offline checks cover corner-following, native yaw, local horizon/count and
completed-route behavior. In-game asset appearance, orientation, terrain
placement and coexistence with active tutorial tracking need runtime checking.
Build log: Output/map-navigation-quest-guidance-check.log.

## Earlier validation

### Menu and guide corrections (2026-10-13)

The standalone Go button was replaced with a native 240x140 destination popup
containing distance (10 units per metre), an approximate ETA from observed
movement speed, Close and Go. Before a movement-speed sample exists it displays
"measuring speed". This is a straight-line preview estimate, not a global-route
ETA; the incremental planner only knows a local frontier.

Guide refreshes now reuse the owned entities via B45300(entity+774, position)
and B25160(entity, yaw), as native tutorial update 6CF290 does. Replanning keeps
the preceding guide visible until updated samples are ready. Surplus markers
are removed individually. The head has a dedicated slot so changing trail length
cannot accidentally reuse its artwork as a ground marker.

The native head is raised by 6CEB90/6CF290 using target model height +20, with a
minimum 30-unit clearance. A location has no NPC, so travel uses character model
height at +2E0 (B221F0) and terrain-resolved destination height. It also applies
the model position via the same +50 getter / +28 setter used in 6CF290, preventing
the navigation component from leaving the head at terrain height. Runtime checks
must confirm visibility while moving, terrain clearance and the popup layout.
Build/check/deployment log: Output/map-navigation-menu-guide-fix-check.log.

Release and 31 native check groups pass. Checks cover fast message clicks,
focus/drag rejection, region crossings, the native map projection, invalid
dimensions, bounded path-search work, wall detours, an enclosed start, and remote
frontiers. The project validator rejects runtime UI/registry discovery and
requires the loading idle guard. The generic native hook lifecycle tests remain
part of the suite.

Build/static and IDA checks do not reproduce an in-game run. On the user's PC,
verify loading, nearby right-click/Go, panning/resizing, Stop/Escape, close/reopen,
obstacles, character changes, and remote destinations on the same landmass.
Diagnostics include input ready, window right release, cursor parent, native
recipient and native right release. Startup readiness identifies the new DLL.
Log: Output/map-navigation-viewer-check.log. Viewer tests additionally check
panning, unequal scales, LTRB containment and nonfinite pan rejection.
