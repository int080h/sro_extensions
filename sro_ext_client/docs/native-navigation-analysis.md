# Native navigation and outdoor navmesh research

For the current binary fingerprint, map presentation, NPC interaction and teleport
flows, see [the world-systems reference](native-world-systems.md). The older
format investigation below remains relevant; the optional traversal-limit role
is now resolved: manager +110 is decremented by CC0680 at terrain edge crossings,
and exhaustion returns 20h. This differs from the outer six-continuation guard.

Read-only reverse engineering, 2026-10-12, v234 `sro_client.exe` in the connected
IDA database. Executable SHA256 is unavailable. These addresses must be verified
again for another client build. No navigation hooks or movement packets changed.

## What is established

The client uses a region manager, outdoor quad cells, object triangle cells,
internal edges, and edges connecting regions. Movement and Auto-Hunt use the same
mutable segment query. The traced movement code advances a direction vector and
queries each step; it does not establish a general shortest-path planner.
`CNavMeshBuilder` is involved in writing mesh data, not evidence of runtime A*.

An offline inspector is available at
[`inspect_nvm.py`](../../tools/navmesh/inspect_nvm.py). It reads extracted assets only. It is not a client
resource dependency or an implementation of the game's movement engine.

## Native manager and query interface

`13B7390` holds `IRegionManager*`. `CB92E0` installs this global; `CB9300` clears
it. Constructor `CD7930` installs `CRegionManagerBody` vtable at `105A5EC`.
The following mappings come from actual vtable entries, then decompilation:

| Vtable byte offset | Implementation | Verified role |
| --- | --- | --- |
| `+2C` | `CCF6A0` | Resolve mutable position to a loaded navigation cell; normalize outdoor coordinates |
| `+30` | `CCB1B0` | Traverse a segment through cells/meshes; modifies destination and returns flags |
| `+7C` | `CC97B0` | Object-space query using cell mesh and placement transforms; exact output contract unresolved |
| `+80` | `CCF610` / `CCECF0` | Look up an already loaded region in a map; returns zero when absent |

Other offsets used by client callers, such as `+54`, `+5C`, and `+68`, are not
yet sufficiently typed for SDK bindings. Do not publish guessed signatures.

### Position layout consumed by the query

| Offset | Observed field |
| --- | --- |
| `+00` | Navigation cell pointer |
| `+04` | Object instance/context pointer |
| `+08` | 16-bit region ID, in a four-byte slot |
| `+0C` | Local X float |
| `+10` | Local Y float |
| `+14` | Local Z float |

Six dwords are copied in `CCB1B0`; some entity position containers include an
additional dword. Do not assume every position object has identical size.

For outdoor IDs whose signed 16-bit value is nonnegative, `CCF6A0` normalizes
X/Z across 1920-unit region boundaries. Low region byte changes with X, high byte
with Z. It makes only one correction per axis, not an arbitrary modulo operation.
Negative region IDs follow a different branch, including small offset retries
when cell lookup fails. Do not apply outdoor rules to dungeon coordinates.

### Segment query semantics

`CCB1B0` receives two mode arguments, source, mutable destination, an optional
limit argument, and actor context. Auto-Hunt uses modes `(1, 1)`, optional limit
zero, and player context. These are observed inputs, not named enums.

- Identical source/destination copies the resolved source into destination and
  returns zero.
- Destination is converted to the source region's coordinate basis when needed.
- The query dispatches through the current mesh's virtual query method.
- Result mask `10000001` terminates traversal; `14` permits continuation through
  another mesh/cell under the tested conditions.
- Continuation also stops at a squared remaining distance below 25. The loop
  returns `10000000` when its iteration counter exceeds six.
- `10000000` can also arise from distance restrictions, out-of-region results,
  or a missing cell. It is not a pure physical-wall flag.
- The routine may rewrite the caller's destination region, coordinates, cell,
  and instance context. Copy the input before diagnostic queries.

The exact distinction between bits `04` and `10`, mode semantics, and the
optional limit's units remain unresolved. This interface is not documented as
thread-safe; it writes manager scratch fields and actor context.

## Loading navigation resources

`CF2100` initializes the map loader and archive file manager. Resource names:

| Resource | Loader | Purpose established from use |
| --- | --- | --- |
| `navmesh/mapinfo.mfo` | `CDEC70` | Region/map catalogue; schema not decoded |
| `navmesh/object.ifo` | `CF0EB0` | Object catalogue indexed by placement catalogue ID |
| `navmesh/objext.ifo` | `CED740` | Extra object metadata used by special placements |
| `navmesh/tile2d.ifo` | `CF1870` | Tile metadata; terrain loader merges per-tile flags |
| `dungeon/dungeoninfo.txt` | `CF1190` | Dungeon catalogue |
| `navmesh/nv_%04x.nvm` | `CDF040` then `CC69B0` | Outdoor region mesh |

RTTI and source strings identify `CRTNavMeshTerrain`, `CRTNavCellQuad`,
`CRTNavMeshObj`, `CRTNavCellTri`, `CRTNavMeshDungeon`, `CRTNavEdgeInternal`, and
`CRTNavEdgeGlobal`. Object and dungeon payload schemas have not been fully decoded.

`CDF040` opens the region file, consumes 12 header bytes, creates a pooled terrain
instance, sets region ID at instance `+8`, and calls `CC69B0`. `CDECF0` separately
finds an object-placement record using region in the high word and instance ID
in the low word of a composite key.

## Outdoor NVM layout

All integers below are little endian. Signature `JMXVNVM 1000` is also emitted
by writer `D17330`. Loader `CC69B0` establishes this sequence:

1. Twelve-byte signature, then u16 object instance count.
2. Each object: 30-byte placement, u16 link count, then count times six-byte links.
3. U32 quad-cell count and u32 metadata value (exact metadata meaning unresolved).
4. Each cell: four float bounds, u8 object-reference count, then u16 indices into
   this region's object instance list. Cell reader is `D09B00`.
5. U32 global edge count, followed by 27-byte edge records.
6. U32 internal edge count, followed by 23-byte edge records.
7. Fixed blocks of `12000`, `9304`, `24`, and `90` bytes.

Placement reader `CEC370` establishes catalogue ID at byte 0, position floats
at bytes 4/8/12, rotation-related float at byte 18, instance ID at byte 22, and
region at byte 28. Bytes 16/17 and 24..27 remain opaque. Preserve them.
Six-byte links are three u16 values; writer strings mention linked object ID,
linked object edge ID, and edge ID, but ordering is not sufficiently established
to rename the parser's raw tuples.

Base edge reader `CBD5F0` consumes 16 geometry bytes, three bytes of flags/side
data, and two u16 cell associations. Global reader `CBD760` adds two u16 region
associations. Geometry is retained as four floats; exact endpoint convention
requires further edge-query analysis. Runtime internal/global edge strides are
`38`/`3C`, whereas file strides are `17`/`1B`; never cast file bytes to runtime
objects. Runtime quad-cell stride is `78`.

Terrain tail block `12000` matches a 96 by 96 grid with eight-byte entries.
`CC69B0` rewrites the upper tile-ID word using flags from `13B7504`. The `9304`
block size matches 97 by 97 four-byte samples, consistent with a height grid,
but individual sample semantics still require terrain query tracing. The last
two blocks remain opaque.

## Validation and limitations

The extracted `tools/Client_Rigid/Data/navmesh` directory contains 6,145 NVM
files. The strict inspector consumed 6,044 to exact end-of-file. A further 101
have shorter tail data and are reported as unsupported/incomplete, not corrupt.
For example, `nv_11a5.nvm` has a 74,680-byte tail versus the loader's 111,544
requested bytes, a difference of `9000`. A legacy/alternate format is plausible
but unverified; the inspector does not silently invent those missing bytes.
Archive reader `931A70` can return a short byte count, and `CC69B0` does not test
the return counts of its final bulk reads. That does not prove these assets cause
the reported stuck behavior.

The five parser regression tests cover complete empty data, short sections,
unsupported signatures, trailing bytes, excessive counts, and invalid object
references. `tools/navmesh/validation-report.json` lists all unsupported files.
`tools/navmesh/ida-evidence.json` preserves selected pseudocode with function
addresses. Pseudocode calling conventions and inferred types are not ABI proof.

Example commands from repository root:

```powershell
python tools/navmesh/test_inspect_nvm.py
python tools/navmesh/inspect_nvm.py tools/Client_Rigid/Data/navmesh --report tools/navmesh/validation-report.json
python tools/navmesh/inspect_nvm.py tools/Client_Rigid/Data/navmesh/nv_7fee.nvm --json Output/navmesh-7fee.json
```

## Movement and Auto-Hunt implications

`B44A60` sets destination mode 1 and computes a normalized planar direction.
`B44E50` configures mode 2, with separate movement/correction state. `B512F0`
computes planar distance and optional direction after a region-coordinate offset.

`B44F10` advances a proposed entity position along its direction, clamps movement
to the remaining distance in mode 1, then calls manager `+30`. `10000000` disables
movement immediately. Otherwise it applies the queried position through entity
virtual `+A0`; bit 1 also stops movement. `B45410` similarly updates a separate
movement position using a frame-time-scaled step and the same query. `B45640`
queries before applying a requested destination through `B45300`.

These are collision-aware segment movement paths. A multi-waypoint detour solver
has not been identified in this pass. In particular, `BD32F0` and manager `+7C`
perform an object-space query; they must not be labeled as a general pathfinding
API merely because the call follows a movement request.

See [Auto-Hunt movement](native-auto-hunt-movement.md) for the confirmed roaming
watchdog gap. A later recovery feature can measure progress and choose another
validated local destination; full route planning first needs edge connectivity,
object transforms, passability flags, and dungeon coordinate contracts decoded.
Use the inspector to explore geometry, then verify runtime contracts before
adding SDK calls. Build validation cannot substitute for an in-game obstacle test.
