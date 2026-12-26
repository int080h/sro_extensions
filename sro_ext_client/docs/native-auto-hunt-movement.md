# Native Auto-Hunt movement and obstacle recovery

Related research: [Native navigation and outdoor navmesh](native-navigation-analysis.md)
documents the region query implementation and an offline NVM inspector.

Read-only investigation, 2026-10-12. No runtime behavior, packets, or DLL hooks
were changed. Addresses refer to the v234 `sro_client.exe` IDA database used
for the existing macro analysis. The current survey reports SHA256 unavailable;
do not treat an unverified executable from another build as compatible.

## Findings

The client has collision queries and some stuck recovery. It is not simply
walking toward every monster without checking obstacles. However, its roaming
state lacks the position watchdog used by its combat and pickup states.
That watchdog also depends on exact equality of three position floats.
These are verified code differences and plausible explanations for the reported
symptom, not a runtime reproduction of the user's particular obstacle.

## Execution and state machine

- `9310A0` creates a `1A4`-byte manager using `49F360`, calls `49BB30`, and
  schedules timer 32 with interval 100.
- `9332D0` routes timer 32 to `4997F0` with manager `11765C8`.
- `4997F0` runs common checks through `498900`, then dispatches state callbacks
  from tables beginning at `11350DC`. A callback returning zero stops the chain.
- The finite-state machine pointer is manager `+0`. `4DBC20` reads its current
  state at machine `+C`; `4DD5B0` applies an event through the transition map.
- `49F920` and `49F940` manage numbered delay slots in `11765D0`.

| State | Confirmed role | State-specific callbacks |
| --- | --- | --- |
| 1 | Support checks, target selection, hunt-area return/roaming choice | `49C9A0`, `49A530`, `49E3A0`, `49A500` |
| 2 | Short reset/re-entry stage | `49AD40` |
| 3 | Berserk evaluation and target-to-combat transition | `49E4C0`, `498AA0` |
| 4 | Travel toward a roaming/return destination, with opportunistic target selection | `49A5C0`, `49E3A0` |
| 5 | Combat and target lifecycle | `498AF0`, `4999D0`, `49C730`, `49E570` |
| 6 | Pickup lifecycle | `498AF0`, `49F0A0`, `49B4E0`, `49E570` |

The 17 transition triples built in `49F360` are `(source, event, destination)`:

```text
(1,1,4)  (1,0,3)  (1,9,4)  (3,3,5)  (3,5,1)
(2,2,1)  (2,7,6)  (5,5,1)  (5,7,6)  (5,12,1)
(5,11,1) (4,6,1)  (4,0,3)  (4,10,4) (4,11,1)
(6,8,1)  (6,11,1)
```

Event 11 already provides a native recovery transition from roaming, combat,
and pickup back to state 1. Do not call it through a guessed ABI: the state
machine owner, enabled state, and game-thread lifetime still require validation.

## Target selection and temporary exclusion

`49DC40` scans the native entity list, rejects dead/invalid and special entities,
checks a skip map at manager `+144`, applies area/ownership rules, and selects
a nearby candidate. It prefers a candidate already engaged with the player.

Before accepting a target it calls a virtual query at `13B7390` vtable `+30`,
passing the player and candidate position structures. A result matching
`0x10000001` excludes the target and can add its ID/time to the skip map.
The complete meaning of every query bit and its handling of different obstacle
classes have not been decoded; this should be called a native obstruction query,
not proof that an entire navigable route exists.

`49E790` removes expired skip entries after elapsed time exceeds `0x1388`
(5,000 in the native time scale), at most one expired entry per invocation.
An unchanged blocked target can therefore become eligible again quickly.

## Roaming and returning to the hunt area

`49BB30(mode=2)` copies the player's position into manager `+4` as the hunt
center. `49AC00` maps range choices to 300/500/700/1,000 world units.
`49A1B0` constructs eight positions at 45-degree intervals and 90% of that
radius, plus the center. It normalizes coordinates across 1,920-unit regions.

`49A390` starts at `rand()%9` and checks all nine candidate destinations through
the same native obstruction query. A clear result sets manager destination
`+24` and applies the requested state event. If all nine fail, it waits 2,000
time units, then uses the stored center and issues movement through `B50BF0`.
That fallback does not repeat the candidate obstruction query at the call site.
The lower-level movement system still runs its own logic; this is not evidence
that it bypasses all collision enforcement.

`49A5C0`, the state-4 travel callback:

1. Treats distance below 10 world units as arrival and emits event 6.
2. Rechecks the current destination; obstruction invokes `49A390(event=10)`.
3. Otherwise calls `B50BF0` toward the same destination when delay slot 22 is
   ready, then arms it for 5,000 time units.

It does not sample movement progress or run `49E570`. A clear query combined
with unsuccessful movement can therefore keep producing the same request.

## Existing watchdog and its limitations

`498AF0` samples the player's position at manager `+150` and starts/maintains
a timestamp at `+16C`, using latch `+170`. `49E570` checks that sample.
It is called by state 5 and state 6, but not by state 4 or the common chain.

The comparison helper `498DF0` is precisely:

```cpp
return a.x == b.x && a.y == b.y && a.z == b.z;
```

`49E570` requires matching region, exact position equality, hunt enabled, and
player state bit `0x04` clear. After 10,000 time units without a qualifying
position change it records the current eligible target in the skip map, clears
selection through `868030`, optionally sends the native pickup-cancel action
when in state 6, resets the latch, and emits recovery event 11.

Consequences inferred from this code:

- Minor horizontal jitter or a height change can reset the timeout even when
  the character makes no useful progress toward the intended destination.
- Roaming can remain stuck without ever entering this recovery path.
- A recovered blocked target can be reconsidered once its short skip expires.

## Movement submission

`B50BF0` sets a destination on the existing player movement manager, invokes
`B508C0`, and updates the native movement visual/controller through `BD3350`.
It is a void helper and can return early under its own conditions. The roaming
callback does not receive an explicit success/failure result from it.

`B508C0` performs movement gating and calls `B50700` when appropriate. `B50700`
uses the existing movement/action request machinery, including opcode `7074`
in one branch and `B50390` in the other. Changing the macro timer into a new
packet loop would duplicate this machinery and is not justified by these findings.

## Recommended recovery design and required confirmation

First record a real stuck episode: native state, region, X/Z displacement,
distance-to-destination, selected target, query result, and request timing.
Check roaming, approach-to-target, active attacks, pickup, slopes, region
crossings, loading/teleportation, and manual movement separately.

A recovery extension should measure meaningful horizontal progress over a
time window, rather than exact XYZ equality. Cover state-4 travel explicitly.
On persistent failure, invalidate that destination temporarily and return
through the native recovery event before selecting a checked alternate route.
Do not repeatedly choose the same rejected point, widen the hunt radius, move
the hunt center, or interrupt active combat merely because the player is stationary.

Candidate thresholds and exclusion duration must be tuned from runtime logs.
The native scheduler/action/acknowledgement path should remain in charge.
Full low-level route generation and server-side movement rejection handling
remain outside this mapped slice. No anti-stuck patch is claimed tested here.
