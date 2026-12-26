# Obstacle routing and smoothness study

The subsequent implementation is described in
[bounded smooth-search implementation](map-navigation.md). This document retains
the original baseline findings; the runtime planner has since changed.

2026-10-16. Scope: explain the supplied slow but successful final journey and
evaluate improvements offline. No runtime DLL or navigation behavior changed.

## Supplied journey

Attachment SHA256:
`3502D1FDC1D7900B1411FFD575348E1B4030615645AB94CEB640C03A3C9C0EED`.
The last trip starts at `route selected distance=165.6 m transfers=0` and ends
at `Destination reached`. It contains 29 cell-query messages, 27 collision-query
messages, 62 collision-rejection messages and two no-movement recoveries.
These are rate-limited messages, not total native call counts. The log has no
timestamps, so it cannot establish exact journey duration or time in each stage.

This journey's delay is after transfer continuation, in walking/planning. Both
recoveries report `reason=no movement progress`. Numerous rejected segments show
detours and search around obstacles. This supports examining planner/recovery
latency; it does not prove a particular prop or native collision defect.

The supplied region `62A8` NVM parses with the existing inspector: 122 object
placements, 334 cells, 17 global edges and 670 internal edges. This identifies
available geometry for further work, not the exact runtime roadblock. Object
mesh shape/passability and dynamic obstacles are not reconstructed by this study.

## Confirmed implementation bottlenecks

| Source behavior | Consequence |
| --- | --- |
| `travel()` expands one node per 100ms | A 96-expansion search can consume about 9.6 seconds of deliberate scheduling before fallback; native-query cost is additional |
| Coarse failure starts a new 50-unit grid | Narrow openings can wait through the entire coarse search before the useful fine search begins |
| Both grids contain 17x17 nodes | Fine spacing halves physical search width: half-width 800 becomes 400 game units; blanket fine search makes broader detours worse |
| Frontier stopping radius stays 500 units | Fine-grid cardinal directions cannot reach that frontier inside a 400-unit half-width; more searches run to their expansion limit |
| `begin_plan()` clears route and issued command bookkeeping | Recovery stops issuing the old route while a replacement is built; the previous server command may still be active, so clearing local state is not itself a physical Stop |
| Continuation starts from the current route's end | Existing route can cover search time, but at a short blocked frontier it can run out before the continuation is ready |
| Follower skips at most two successors, with 350-unit checked chords | Fine-grid paths can retain unnecessary intermediate commands; more aggressive shortening helps some layouts but is not the main general bottleneck |
| Recovery waits for two seconds without progress | Visible stalls exist even before replacement-search delay; reducing the timeout alone risks treating slow valid movement as failure |

The result-zero rejection with endpoint delta 14 in the pasted log must not be
ignored. Current acceptance requires the native endpoint within five game units
of the requested point. A rewritten/clipped endpoint is not a verified clear
segment merely because the flag value is zero. Do not improve apparent smoothness
by weakening collision masks or endpoint checks.

## Experiment

[planner_study.cpp](../../tools/navigation/planner_study.cpp) compiles the actual
`navigation_model.hpp` planner, runs analytic rectangle obstacles and compares
the current two-successor lookahead proxy with a farther-first checked lookahead.
Every shortcut is collision-checked against the synthetic geometry. This is not
a simulation of the complete server follower, turn timing, actor width, loading,
or the native mesh. Search legs are evaluated serially; actual rolling lookahead
can overlap search and movement, so summed scheduling time is not travel delay.

Results: [planner-study-results.json](../../tools/navigation/planner-study-results.json).
`scheduled_search_ms` is one-node steps multiplied by the current 100ms interval,
not measured native-query time or a predicted in-game arrival time.

| Synthetic case | Strategy | Scheduled search | Collision callbacks | Follow proxy commands |
| --- | --- | --- | --- | --- |
| Open 165.6m | Current | 1.7s | 58 | 6 -> 6 |
| Wall detour | Current | 0.7s | 27 | 2 -> 2 |
| Rear-opening enclosure | Current | 2.1s | 65 | 4 -> 4 |
| Offset blocks | Current | 2.9s | 119 | 7 -> 7 |
| Narrow opening | Current coarse/fine | 20.0s | 410 | 3 -> 3 |
| Narrow opening | Fine first | 1.0s | 42 | 3 -> 3 |
| Offset blocks | Fine first | 23.3s | 501 | 13 -> 7 |

The enclosed-start case remains unreachable; no synthetic route is forced
through a wall. All seven reachable scenarios completed. The narrow-opening
current strategy repeated 166 directed query pairs across its searches; this
motivates measuring reuse, but does not establish that a per-search cache alone
would remove all 166 calls. Reusing native results across actor/world changes is
unsafe without an explicit invalidation contract.

The key result is adaptive resolution, not universally smaller cells. Farther
lookahead changes neither commands nor route length in most tested cases, and
can add collision calls in a rear-opening enclosure. It helps dense fine-grid
routes, where the same 350-unit clear chord spans more than three points.

## Recommended implementation sequence

1. Replace the 100ms node cadence with resumable search slices limited by both
   native query count and elapsed work. Initially target a small frame budget
   and a conservative hard query cap, then tune from user-PC measurements.
   Neighbor expansion must retain a cursor: one current node can issue up to
   nine segment tests, so simply running several nodes per frame is insufficient.
   A single native call cannot be preempted by this frame budget; keep finite
   traversal limits, slow-call stopping and the hang flight record.
2. Keep useful route sections during replacement planning. Rejoin a replacement
   only through a freshly validated segment from the live actor; retain the
   current command only while it is progressing and still usable. A blocked
   current segment must not be followed just to hide a pause. Schedule lookahead
   using remaining route travel time and measured search latency rather than
   one fixed frontier distance.
3. Refine locally when coarse expansion is blocked or repeatedly unproductive,
   instead of spending the entire coarse allowance first. Preserve world-space
   coverage when changing resolution, or use a sparse/coarse-to-fine graph.
   Avoid replacing every coarse search with the physically smaller fine grid.
4. Use bounded farthest-visible lookahead and route-segment projection to avoid
   unnecessary intermediate commands and missed waypoint disks. Revalidate
   shortcuts; preserve the final arrival radius. Add clearance/turn-aware checks
   around corners rather than assuming a collision-free centreline gives the
   actor enough space to turn. Actor clearance still needs native evidence.
5. Build a hierarchy from actual cell/portal connectivity for larger roadblocks.
   The present 500-unit Euclidean frontier can repeatedly lead towards a barrier.
   Full object/dungeon adjacency, side semantics and passability must be decoded
   before using an offline graph as authoritative navigation.

Before runtime tuning, record plan start/completion/expansion/query counts,
coarse/fine selection, remaining route distance/time, command send/progress times,
recovery durations and native-call latency distribution. Those counters can
separate search waiting, real walking detours, server correction and rendering
cost. The current rate-limited log cannot distinguish all of them.

Acceptance cases should include a narrow entrance, rear-open enclosure, long wall,
alternating roadblocks, moving NPCs, mounted travel, region seams and a teleport
followed by an obstacle. Require fewer stationary intervals without increased
wall clipping, query spikes, correction loops or false arrivals. Preserve manual
movement cancellation, Stop/Escape and world-identity checks.
