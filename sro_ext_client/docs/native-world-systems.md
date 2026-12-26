# Native map, navigation, teleport and NPC systems

Research reference, 2026-10-16. Start here for future changes in these systems.
This is a broad client-side audit with explicit coverage limits, not a claim that
every portal, dungeon, NPC action or server rule is completely reversed.
The working extension runtime was left unchanged during this pass.

## Binary and evidence

The active IDA input records `C:\Users\alpka\Desktop\sro_client.exe`.
Its recorded MD5 matches the current `debug/sro_client.exe`:
`4A9B23AD084EE3C7138146FC454FBB11`. The local executable SHA256 is
`13CE3A3810CC0EC48589BB2F26C2FE720BDB5358F121AE6E153E2B5F0795D6F2`.
Addresses and offsets below apply to this executable only.

Evidence captured during this audit is in
[ida-evidence-2026-10-16.json](../../tools/navigation/ida-evidence-2026-10-16.json).
It includes raw decompiler output and explicit failed decompilations. Register
inference in that output is not an ABI declaration. Particularly small getters
may inherit incorrect argument lists from callers. Verify assembly before binding.

Related references:

- [Navigation geometry and outdoor NVM format](native-navigation-analysis.md)
- [Auto-Hunt state machine and movement](native-auto-hunt-movement.md)
- [Current extension behavior and fixes](map-navigation.md)
- [Offline textdata catalogue](../../tools/navigation/textdata-catalog.json)
- [Research tool instructions](../../tools/navigation/README.md)
- [Obstacle routing and smoothness study](navigation-smoothness-study.md)

## System boundaries

```mermaid
flowchart LR
    Assets[Archived map and reference data] --> Map[Native map controller / viewer]
    Map --> Projection[Screen and world projection]
    Projection --> Goal[Extension destination]
    Goal --> Route[Extension transfer graph and local planner]
    Route --> Query[Native mutable collision query]
    Query --> Move[Native movement command]
    Move --> Server[Game server]
    Route --> Select[NPC selection 7045 / B045]
    Select --> Transfer[Teleport 705A]
    Transfer --> Server
    Server --> Landing[Reset / live actor landing]
    Landing --> Route
    Tutorial[Authored quest paths] --> Guides[Native scene arrow entities]
```

Map drawing and quest guidance do not prove that a walkable route exists. The
extension's local grid and approximate transfer graph are extension code. Native
movement performs collision-aware segment traversal; a native arbitrary-goal
global shortest-path API has not been established.

## Coordinates and object identity

Outdoor region IDs use low byte for X and high byte for Z. Each region spans
1920 game units. Absolute outdoor coordinates are `rx*1920+localX` and
`rz*1920+localZ`; the UI convention is ten game units per displayed metre.
Signed-negative 16-bit region IDs select dungeon/instance behavior. Do not apply
the outdoor formula to those regions or infer their floors from byte arithmetic.

The query position is 24 bytes: cell pointer `+00`, instance pointer `+04`,
region in a padded dword `+08`, then float X/Y/Z at `+0C/+10/+14`.
The live actor position begins at character `+74`. Cell and instance pointers
are world-lifetime objects; never preserve them across loading or put them in an
offline route. Preserve an actual actor's source context during collision checks.

`B24030` resolves the native world registry by UID. NPC reference ID at `+2D4`
identifies the static definition, not an interaction UID. The registry key is
used for requests; local-character `+30` is a verified fallback UID through
`B24100`. `+10` is not a valid UID shortcut. Character name at `+110` is the
preferred stable identity; optional `+8C8` can be empty. Recreated actors can have
a different UID while still representing the same character.

## Native map presentation

| Address / object | Verified responsibility |
| --- | --- |
| `FEEF34` | Vtable of the observed `CNIFWorldMapView` |
| `FEEE0C` | Vtable of `CNIFWorldMapRenderPanel` |
| `1179638`, getter `6F71A0` | Shared map controller pointer |
| `6E5280` | Reads render-panel rectangle and publishes LTRB to controller `+20..+2C` |
| `6E59A0` | Size/position update followed by rectangle publication |
| `6E59C0` | Visible-panel update; follows current actor unless drag/manual map state prevents it |
| `6E5B30`, `6E5B70` | Forward input to controller virtual `+08/+0C`, update panel latch `+354` |
| `6E5480` | View visibility changes, associated panels, controller notification |
| `6FD390`, `6FD360` | Set/reset viewer target region, XYZ, target/floor parameter and state |
| `6FD470` | Region/XYZ to map-image coordinates, with distinct outdoor/dungeon branches |
| `6FCD80` | Applies viewport and integer-truncated pan to drawable placement |
| `ABC210` | WLocalmap record reader; image sizes, bounds, texture and scaling fields |
| `6E4C70` | Dungeon-map record reader |

For the observed outdoor viewer, `6FD470` subtracts region origin `(135,92)`,
uses 192 metre region spacing and divides local X/Z by ten. Image X/Z scales
are separate; vertical display is inverted. `6FCD80` truncates pan before
placement. A destination marker must retain world coordinates and be projected
again after pan/zoom/layout changes, using the actual render viewport.

World/regional/dungeon maps are separate data records and modes. The older map
implementations (`FFB564` and `FEDC0C`) have different layouts from `FEEF34`.
Do not cast their offsets interchangeably. Generic input hooks at `77AE80` and
`6C60D0` are existing extension integration points, not a universal map structure.

## Native movement and collision

| Address | Responsibility / implication |
| --- | --- |
| `13B7390`, vtable `105A5EC` | Region manager global / body implementation |
| `CCF6A0` | Resolve loaded cell; outdoor normalization adjusts one region per axis |
| `CCF610` -> `CCECF0` | Loaded-region lookup through embedded manager |
| `CCB1B0` | Mutable segment query; stores actor and scratch state in manager |
| `CC0680` | Terrain cell-edge traversal and object/region transitions |
| `CC0520` -> `CBFF90` | Tests associated object placements against the segment |
| `CC97B0` | Object-space query; placement-dependent transform and output matrix |
| `B50BF0` | Store pending native destination and submit through `B508C0` |
| `B508C0` | Movement availability, zero/unchanged-destination suppression, dispatch |
| `B50700` | Serialize native movement or a special target-action branch |
| `B50390` | Actor-sensitive request path: `7021` or `70C5`, with native checks |
| `B50270` | Movement payload writer; different outdoor/dungeon coordinate widths |
| `B50690` | Explicit position command through `B50390`, avoiding the ordinary suppression path |
| `9C1240` (`B021`) | Server movement update, destination/correction and actor movement modes |
| `9C2340` (`B023`) | Server correction/stuck update: UID, region, XYZ and orientation |

`CCB1B0` copies the optional limit into manager `+110`; null means `INT_MAX`.
It passes manager `+10C` as traversal state. `CC0680` decrements the second dword
when crossing an edge and returns `20h` when exhausted. This is distinct from
the outer `CCB1B0` mesh-continuation guard which stops after more than six
continuations. Finite terrain work alone cannot prove every native nested call
is bounded in wall-clock time.

`10000001h` terminates the outer query; `14h` permits continuation. `10000000h`
can indicate missing geometry or bounds/iteration restrictions as well as blocked
movement. `20h` means traversal exhaustion at the verified branch. Zero result
alone is insufficient: the query can rewrite the endpoint. Compare the actual
endpoint with the requested position before accepting a segment.

`CC97B0` requires an object mesh and subtracts placement translation before
calling its mesh method. It copies a 4x4 transform from placement `+20` or `+68`,
with corresponding position origins `+60` or `+A8`, depending on parent mesh type.
This is evidence of object-local geometry, not a general route generator.

The manager mutates shared scratch fields and context; there is no established
thread-safety contract. Retain game-thread execution and bounded local batches.
Never call a native resolver for arbitrary unloaded distant regions to discover
a whole-world route. Navigation geometry is in `Data/navmesh`, not textdata.

## NPC selection, capability menus and actions

```text
CGInterface / click on live UID
  -> 878EA0 -> 7045 [u32 UID]
  -> 99C7A0 handles B045
     success: u8(1), u32 UID, then class/capability-dependent payload
     failure: u8(2), u16 error
  -> resolve live object, populate native NPC menu/capabilities
  -> selected menu record -> 7E18E0
     -> ordinary server action 7046 / B046, or local submenu,
        or standard gate 705A, or special action-specific flow
```

`883230` is the native fixed resource lookup for NPC dialog ID `1E` through
CGInterface's resource manager. Dialog visibility is byte `+61`; `7E4940`
copies selected UID from `+7CC`; `7E4960` returns reference ID from `+7C8`.
`7E4880` returns the dialog's action/menu component. The same offset numbers in
that separate component do not have the dialog's field meanings.

Selecting the same already-open NPC follows a different branch in `878EA0`;
do not resend selection every tick. `B045` must be correlated with the requested
UID. Only its prefix is uniform; the rest varies by native class and capability.
`99C7A0` handles special store/dungeon strings, server capability bytes and
class-specific fields before constructing actions. `npcinteraction.txt` in this
extraction has zero data rows; it cannot describe every live menu.

`7E18E0` dispatches 24-byte menu action records. In the verified gate branch:
`+00` is action kind (`0Ah`), `+0C` is destination gate, `+10` distinguishes
submenu from destination choice, and `+14` is an enabled byte. Other kinds reuse
these fields differently. It sends many ordinary `7046` actions as selected UID
plus an action byte, but payloads are action-specific, not a universal template.

`99A890` handles `B046` status and action type, opening the corresponding native
service UI on success or reporting a two-byte error. `8794D0` sends `704B` with
the native selected target and updates interaction state; `992E20` handles `B04B`
and clears action state. Do not treat `704B` as a required prelude to every gate:
the standard gate branch directly calls the teleport helper after selection.

## Teleport types and lifecycle

| Flow | Verified request construction |
| --- | --- |
| Standard gate/ferry | `915A20(uid, gate, 2)` -> `705A`: u32 UID, u8 type=2, u32 gate |
| Native menu kind `10h` | Calls `915A20(uid,0,1)`; only common UID/type prefix is written by helper |
| Native menu kind `2Ah` | Runtime instance-quest teleport: `705A` with UID, type=3, action-specific byte |
| Native menu kind `2Bh` | Calls helper type=5 with option 2 or 3; helper serializes option as one byte |
| Optional teleport catalogue | Separate `refoptionalteleport.txt` loader; not interchangeable with type=2 gate links |
| Rebirth-point appointment | `B059` handler `992950` displays native rebirth-point confirmation; do not label it general destination arrival |

`915A20` uses native throttle `93FE20`, sets native request state with `94AA50`,
and records destination through `574AD0` for helper types 2/5. It returns after
request submission, not arrival. A zero-ms trace return does not prove success.

Registration in `97B690` maps `B05A` to `98FDA0`. Status 2 reads u16 error and
reports it through native UI; no UID or gate accompanies that error. `34B5`
maps to `97B100`, which sends the native `34B6` acknowledgement and calls
`979500` for reset/loading. Never replace or duplicate that handshake.

The user's successful 2026-10-16 log confirms landing at gate 45 despite
`response_rejected=1`, with UID changing from 28353 to 28417. Continuation then
walked to absolute `(319860,187800)` and reported `Destination reached`.
This proves that observed journey worked with the reconciliation logic; it does
not establish why the server also returned 0001 or that every transfer omits reset.

The extension preserves final destination and remaining itinerary, accepts settled
matching landing with the same character identity, and replans from the new live
actor. A pending error alone cannot override that physical evidence. No matching
landing still causes bounded failure, not an automatic request loop.

## Reference tables and loading

`943C10` constructs archive-relative textdata filenames; `A98A60` dispatches
record loading. Files in this checkout are research copies, not loose-file
dependencies of the running game.

| File | Loader selector / entry | Role |
| --- | --- | --- |
| `teleportdata.txt` | `12h`, reader `AC4090` | Gate ID, code, NPC ref, name key, region, landing XYZ, range |
| `teleportlink.txt` | `13h`, reader `AC44D0` | Directed link, fee, flags, five condition triples, category |
| `teleportbuilding.txt` | `14h` | Separate building/store/NPC definitions; much larger record |
| `npcpos.txt` | `1Dh`, getter `AC9820` | Spawn position by ref; differs from landing coordinates |
| `wlocalmap.txt` | `86h`, reader `ABC210` | Map textures, dimensions, bounds, labels and scales |
| `dungeonmap.txt` | `87h`, reader `6E4C70` | Dungeon floor/map definition; requires separate coordinate contract |
| `worldmap_localinfo.txt` | `04h` | Native map-local records/icons |
| `worldmap_instanceinfo.txt` | Separate file-manager path in `943C10` | Instance-map metadata; not a normal outdoor gate graph |
| `refoptionalteleport.txt` | `4Eh` | Optional positions with region `+3C`, float XYZ `+40..+48`, more conditions |
| `worldmapguidedata_region.txt` | `5Dh` | Guide records associated with regions |
| `npcinteraction.txt` | `7Eh`, parser `6D0FE0` | Optional interaction reference records; empty in this snapshot |
| `pathpointdata.txt` | Tutorial reader `C15D40` | Authored quest path points, not navmesh connectivity |

GlobalDataManager base is `117EE20`. Existing verified maps include gate data
`+434`, directed links `+440` and spawn positions `+4B0`. `AC3FE0` and `AC4570`
return record payloads at object `+8`; account for this adjustment when comparing
native payload-relative offsets with object-relative SDK reads.

Gate object offsets: ID `+08`, NPC reference `+28`, region `+48`, integer XYZ
`+4C/+50/+54`, range `+58`. Link object offsets: source/destination `+08/+0C`,
base fee `+10`, flags `+14/+18`, condition types `+1C..+2C`, lows `+30..+40`,
highs `+44..+54`, category `+58`.

Link file condition triples are interleaved, while runtime arrays are separated.
Including service at column zero, native link category is column 21. Twelve
custom rows have 23 fields and a trailing `100`; category at column 21 is zero
on those rows. `AC44D0` reads only the preceding fields. Preserve/report the
extra column; do not silently shift the native schema or edit game data.

Current offline catalogue: 322 active gates (212 outdoor), 360 directed links,
18,517 NPC-position rows, 30 local-map records, 26 dungeon-map records,
19 instance-map records, 1,387 local-info rows, 39 optional-teleport rows,
and 72 authored path points grouped into five paths. Only 43 gate NPC reference
IDs have spawn matches in npcpos; absence does not imply that a building/portal
cannot exist live. The running 220-link eligible subset is a different filter
and must not be equated with the full offline table.

`7DB2C0` builds actual native gate choices from the source gate's link list,
filters link content against `1151CF8`, applies special tomb counters, and calls
`7DA490` for price adjustment. The latter adds/subtracts a percentage and checks
native ownership/community state. `7E18E0` gate choice performs further group /
region checks before submission. Base fee plus a satisfied level condition is
therefore not a complete native eligibility or pricing implementation.

## Guidance artwork and ownership

`6CE580` selects authored tutorial route names; `C15D40` reads their points and
`C180B0` samples segments. `C17000` creates a scene entity from a BSR and starts
animation; `6CF290` updates transforms. Native assets include
`res/etc/tuto_arrow_way.bsr`, `tuto_arrow_head.bsr` and `tuto_waypoint.bsr`.
Scene guidance is distinct from animated DDJ map markers. Do not render a whole
DDJ animation strip as one icon or share/removal-own the quest system's entities.
The existing extension tracks its own guide entities and only removes those.

## Remaining work before claiming complete navigation support

| Area | Coverage and next evidence needed |
| --- | --- |
| Outdoor cells and region edges | File sections decoded; need full edge-side, passability, object adjacency and transition semantics for a trustworthy global graph |
| Object and dungeon meshes | Runtime transforms/query branches identified; full binary formats, floors and entrance/exit topology remain incomplete |
| Native query modes | Observed caller values and masks recorded; all mode bits need representative caller comparisons |
| Native movement | Submission, correction and stop paths traced; actor/mount/special action branches are not interchangeable |
| NPC services | Selection and action dispatch traced; each service payload and server permission rule needs its own schema |
| Teleport eligibility | Standard links and several request types mapped; content, jobs, ownership, quests, items, cooldowns and instance admission are not fully modeled |
| Server error 0001 | Client error parsing verified; server cause and correlation remain unresolved |
| Packet names | Use native registration and handler behavior; legacy SDK labels alone are insufficient (e.g. `3200` handler changes a ratio, despite its old position-update label) |
| Runtime coverage | Supplied gate-45 journey succeeded; this does not test every ferry, city, mount, dungeon, obstacle or loading path |

Future work should start with the relevant row above and the captured native
callers, rather than enlarging guessed signatures or loosening collision checks.
