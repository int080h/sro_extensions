# Connected route search

The travel plugin uses `route_planner`, a sparse eight-neighbor A* graph with
configurable spacing (`75` units for initial/continuation searches and `50`
units for fine retries/recovery). Discovered coordinates are indexed by signed
grid position; an ordered queue selects the next node by path cost plus a
weighted octile distance estimate (`1.02 * octile`). Cardinal neighbors are
evaluated in two phases: all four cardinals are probed first and only committed
to `open` once the full 4-way wall clearance penalty (`0.35 * spacing` per
blocked cardinal) is known, while diagonal moves skip pinched corners and carry
wall/corner clearance penalties. `step_queries_3d` propagates resolved surface
`y` heights across A* nodes and shortcut smoothing so bridge/ramp approaches
keep elevated heights over water or lower terrain. Improved costs replace the
parent and queue a fresh entry; stale queue entries are discarded. The search
retains its current neighbor and resumable corridor-checked string-pulling state
across slices.

There is no fixed local rectangle or 500-unit partial-success frontier in the
active search. When `leg_destination()` lies inside loaded navigation regions,
success requires a checked connection to the actual destination or its
configured NPC interaction radius, followed by resumable post-smoothing with
parallel corridor checks (`18` unit offset) on non-collinear shortcuts up to
`300` units. When the search crosses out of loaded `CRegionManagerBody`
streaming windows (`~5x5` regions around the actor) toward an unloaded remote
goal, `step_queries_3d` checks `is_region_loaded`, leaves unloaded neighbors
out of wall-penalty state, and terminates cleanly at the loaded goalward
frontier (`partial()`, `blocked_frontier()`). `travel()` waits briefly for
post-teleport region streaming (`touched_unloaded()`) if no neighboring region
is ready yet, and triggers `extend_plan()` once the frontier probe's region
streams in so multi-region legs chain across loaded chunks without flooding
all loaded regions. Every discovered connection uses the existing native segment
callback, resolving connected destination heights from the source floor height
and falling back once at `height + 60` when terrain-level resolution fails under
an elevated placed object cell (`out.instance != nullptr`, such as a bridge deck
over water). Native cells and instance pointers are not retained across ticks;
an intra-slice cell cache is scoped to and cleared within each `step_queries`
/ `step_queries_3d` call.

Planning runs every tick using QPC-bounded slices (`64` queries / `2200` us for
initial/recovery, `24` queries / `1000` us for extensions), avoiding
`CICGuard` (`0x10411AC`) `22`-unit deadzones, verifying native command
acceptance in `CGInterface+6B0`, tracking the active mounted/foot movement
actor (`0x1199118`), blending corners safely, treating arrivals within `8`
units of a `0x7021`-truncated waypoint as reached, and recovering immediately
when native movement stops short (`+0x820`). Graph storage is limited to `32768`
discovered nodes. Exhaustion reports a search limit separately from an empty
reachable frontier. The graph only sees geometry available through the native
callback: it does not load remote regions or decode object/dungeon topology
independently. It is a sparse collision-query planner, not a claim that a
complete world navmesh graph has been implemented. The old `local_planner`
remains for offline comparisons.
