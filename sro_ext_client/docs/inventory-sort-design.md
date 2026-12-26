# Native inventory ordering (v234)

Implemented in `plugins/inventory_search/sort_plan.hpp` (value-only planner),
`sort_runtime.cpp` (native execution), and `inventory_search_plugin.cpp` (Tools UI).

## Tools actions

Click Sort in Tools. Choose Current page (default) or All pages, then:

- Type / name groups ordinary items by native family, localized name and reference ID.
- Combine / pack merges compatible ordinary stacks up to the native stack limit,
  then fills gaps while preserving the remaining occupied item order.
- Stop ends scheduling. Moves already sent can finish; completed moves stay in place.

Search and Sort use borderless native CIFWnd content pages under the Tools selectors.
Search filters have two rows of three full-width labels. Quest/event collection
items have their own Quest category, sorted last among occupied items; Fellow
equipment is grouped with Pets. The inventory caption toggle uses the archived
20px Craft icon, centered vertically with the native close control. Switching
panes, collapsing Tools, closing inventory, changing player/process or disabling
the plugin stops scheduling and restores search effects. Equipment and locked slots
are never part of the bag plan. Type/name sorting never swaps ordinary duplicate templates into each other.
Pack explicitly combines matching expendable references only when their native
binding flags match, bit two is clear, and binding-one lease fields match. Sorting can change the order of equal
instances indirectly through swaps. Special COS and timed expendables stay pinned.

## Verified native path

- `CGInterface` dispatcher `0x87E790`: source/destination kind 70 (`0x46`),
  zero-based bag slots, quantity -1, extra 0. The native code validates capacity,
  modal/pending gates and target availability, adds 13 to wire indices, activates
  its own pending timer and serializes `0x7034`.
- Its return byte is destructor residue, not a success indicator. The wrapper only
  reports that dispatch was attempted. Native pending flags are never altered by us.
- `0x741930` reads pending byte `0x1179D80`. `0x884210(true)` starts the native
  3000 ms timer. `0x1177408` is an additional native blocking flag.
- `0x98E1E0` handles `0xB034`, reads the result and clears native pending state.
  `0x98D860` parses ordinary operation 0 as source, destination, uint16 count,
  and additional-operation count. Rejection result 2 has a uint16 error.
- `0x97DB10` maps operation 0 bag wire slots to kinds 70/70. `0x989520` then
  copies both live items, applies the acknowledged quantity and updates native bag
  slots through `0x7976C0`. Different-template full moves swap the item values.
- `0x581980` identifies special COS (pet family, TypeID3=3, TypeID4=1). Native
  target matching compares reference +0x2D8 and can select operation 0x27 even
  between different reference IDs. These slots are excluded from movement.
- Timed expendables (TypeID3=5, TypeID4!=1) have no ordinary deserialized count.
  These also stay pinned. Other expendables use the native low uint16 at CSOItem +9C;
  equipment, pets and other ordinary families move with count one.
- `0x9D65D0` compares reference IDs at +34. `0x9D6260` compares the binding
  structure at +170: flags +17C must match with bit two clear; flags-one requires
  equal lease fields +184/+188. `0x989240` adds compatible counts, fills the target
  up to reference +1C0 and leaves any remainder in the source. Empty source items
  become inactive. Pack simulates this state change and waits for native readback.

## Execution contract

Snapshots contain at most 96 slots, item reference, instance value, quantity,
equipment upgrade and pinned state. A deterministic plan works only within its
selected range. No cached game item pointers are kept in the plan.

Each move waits for an exact ordinary B034 confirmation (source, destination,
full source count (or transferred count for a capped combine), no auxiliary operations), the expected resulting snapshot and
cleared native pending state. Existing packet events run before the game handler,
so a response alone cannot advance the plan. Snapshot updates alone cannot either.
Poll snapshots every 50 ms while ordering, and leave 200 ms after a confirmed move
before scheduling the next. No new hooks, raw packet injection or client assets.

Stop on rejection, malformed/unrelated response, unexpected quantity/item/capacity,
owner change, unavailable data, closed/hidden inventory or five seconds without
progress. Stop never clears the native gate, retries or rolls back a sent move.

## Validation

`build.ps1 -Configuration Release -Check` passes all 28 checks. Ordering coverage
includes 10,080 permutation/mode cases with holes, duplicate templates, quantities,
upgrade values and pinned slots; stack consolidation, overflow/remainders,
binding/lease compatibility and page-scoped combining; full 96-slot bags, partial/unlocked pages, scope
boundaries, response/update ordering, native busy gating, pacing, rejection,
truncation, timeout, cancellation and unexpected changes.

Game execution is only available on the user's PC. First test Current page with
Pack, then Type / name; verify item counts/quantities, progress and Stop. Test all
unlocked pages, close/reopen, switch Search/Sort and manual inventory changes.
