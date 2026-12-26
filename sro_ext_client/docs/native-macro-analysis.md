# Native SRO Macro investigation

Analysis date: 2026-10-09. Read-only IDA investigation; no macro behavior changed.

## Binary identity

The active IDA database records an older input path, but its recorded input SHA256 matches
`C:/Users/alpka/Desktop/Game/debug/sro_client.exe`:
`13CE3A3810CC0EC48589BB2F26C2FE720BDB5358F121AE6E153E2B5F0795D6F2`.
Addresses below refer to that executable. Decompiler register/argument guesses are not SDK signatures.

## Conclusion

This is a hybrid implementation: the client contains automation decisions, timers and native UI;
macro enablement and configuration changes use a server request/response contract.
It should not be treated as a purely local checkbox feature. Server implementation and persistence
were not independently reversed in this investigation. Offline automation is not established.

## Verified client evidence

- `0x6279A0`: builds the native potion, skill and hunting controls using archived macro icons.
- `0x6273A0`: hides unavailable macro categories according to capability flags.
- `0x4A26A0`: sends an on/off request for category 0/1/2 with opcode `0x7554`, gated by capability flags.
- `0x4A3050`: sends settings with the same opcode; potion settings include a 64-byte block,
  skills include configured lists, and hunting settings include a nine-byte block.
- `0x9BF570`: registers opcode `0xB554` to handler `0x9BCEE0`.
- `0x9BCEE0`: parses success/error replies; updates enabled flags, starts/stops native managers,
  and copies edited settings to active settings after successful save. Failed requests show errors.
- `0x9310A0`: lazily creates the native manager, initializes the selected mode and schedules a timer.
- `0x875CC0`: native timer dispatch calls potion checks (`0x926920`, `0x9269A0`,
  `0x926A10`, `0x926A90`, `0x926B40`, `0x926BD0`).
- `0x926A90`: compares a native pet resource value against the configured threshold, checks state,
  invokes the native potion action and rearms its timer. `0x9267A0` uses native quickslot actions.
- `0x49C9A0`: walks configured skills, checks equipment compatibility, native availability/cooldown,
  handles equipment switching and invokes the native skill action; uses debounce timers.
- `0x49AC00`: converts hunting radius selection to native 300/500/700/1000 units.
- `0x49AA40`: evaluates elapsed hunting time and requests native return behavior.
- `0x49A800`: checks return-item availability/state/cooldown, uses the native slot action,
  and emits distinct reasons (HP/MP supply, durability, hammer, time).
- `0x49B140`: scans inventory for repair hammers and uses the native item dispatcher.

Full hunting target selection/pathfinding and every pet trigger remain to be mapped.
A function at `0x49BD80` did not decompile; do not infer its behavior from a table entry.

The later [Auto-Hunt movement investigation](native-auto-hunt-movement.md)
maps target filtering, roaming, state transitions, movement submission and the
existing position watchdog. It also checks `49BD80` in assembly: that common
callback handles dead-player/revival gating, not roaming stuck detection.

## Suggested enhancement order

1. Native status companion: potion/skills/hunt status, configured radius, potion stock, and last
   verified stop/error reason. Use existing events and read-only state first.
2. Named profiles per character: capture supported native fields; apply through the existing save
   request and wait for acknowledgement before showing the profile as active. Keep enablement separate.
3. Clear potion setup: exact numeric thresholds, native item previews, shortage warnings, and links
   to the existing Supplies monitor. Character and pet settings remain distinct.
4. Skill list usability: native icons, readable ordering, and explanations for unavailable skills.
   Investigate native list operations before adding reorder controls.
5. Hunting-area visualization and explicit pause/resume controls after mapping the coordinate and
   native state-machine contracts. Respect server capability/permission replies.

Avoid replacing the scheduler with another loop, fabricating server replies, or enlarging native
settings blocks without server support. Do not duplicate options already provided by native
return, repair, revival, pickup and radius settings. Runtime checks need the user's game PC.

## Implemented companion

Macro Tools is embedded in CNIFMacroWnd, opened with **Profiles** beside
Auto-Hunt. There is no separate tools editor or caption + launcher. The native
three tabs restore their existing pages; Profiles contains Status, Profiles,
Potion stock, Skill order and Hunting area. The floating monitor remains optional.

Four named profiles are stored with their character identity in client settings.
Profiles capture confirmed settings, never the running state. Applying requires
all modes off and the embedded Profiles page selected. Each changed category uses the native
0x7554 serializer and waits for a matching successful 0xB554 reply. The reply
handler copies staged globals rather than server-echoed settings, so the pending
category is restored before that handler runs and confirmed active state is
checked before sending the next category. Rejection retains already accepted
categories; a timeout prevents further requests until a reply or world reset.
Current weapon-slot bindings and the native third skill list are preserved.
Profiles do not automatically start automation.

Potions exposes the eight native triggers, exact 0-100 thresholds, native item
previews and cached inventory stock. Item selection remains in native Options.
Skills shows attack/support lists, learned-state warnings, MP cost, cooldown and
order controls. Reordering requires skills and hunting off. The native vector
assignment at 0x625B40 maintains game-owned allocation; no foreign allocator is
installed in the native vectors.

Cooldown timing is read from 0xB0C2B0 (remaining milliseconds), not 0xB0C1E0,
which returns a progress fraction. The update at 0xB0C0A0 confirms these units.
MP and base cooldown use existing runtime skill-data queries, cached per page.
The hunting center is captured by 0x49BB30 at manager +4; region/position is read
at +0xC/+0x10/+0x14/+0x18 and converted using the existing world-coordinate
convention. Before hunting starts, the circle previews the player's position.
This is a ground-plane radius indication, not terrain or pathfinding analysis.

The compact monitor reports modes, stock, radius and server responses. Native
stop detection directs players to the game's system message; exact stop reasons
are not exposed by the current event coverage. No new scheduler or engine hook
was added. Local checks validate the profile codec, bounds, reply parsing,
category sequencing and config roundtrip. Visuals, native calls, acknowledgements,
character transitions and unload still require testing on the game PC.


### Native caption launcher parent

The 0x883C20 getter resolves map key 0x5A to CNIFMacroMenuWnd, not CIFWnd.
The initial caption launcher was rejected by the builder's CIF-only parent
check. Direct control creation/find now explicitly accepts this verified class;
archive section loading retains the CIF resource-map guard. The native creation
path 0xD62410 sets the CGWnd parent and calls vtable slot 7. CNIFMacroMenuWnd's
primary vtable at 0xFE1C14 uses 0xD6BC70, the common child-list insertion path.
Child lookup at 0x407E50 likewise uses the common CGWnd list and unique ID.
The SDK getter validates the exact class before exposing this parent. A stale
launcher binding is recreated after native destruction. Its position is (10,8),
20x20 in the native caption; movement and visibility follow the native parent.
Runtime checks: open/close Macro, click +, drag it, change characters, and reopen.


### Populated skill lists and page availability

0x9BBA00 assigns only byte 0 of the temporary four-byte skill slot before
copying the eight-byte entry into native vectors (0x625CA0). 0x625840 consumes
an unsigned byte slot; 0x4A3050 serializes only that byte. The upper slot bytes
must be discarded when reading native state. Treating them as a full integer
incorrectly rejects populated vectors and prevented every companion page from
being created. The SDK now canonicalizes only native reads; persisted profile
validation remains strict. A zero capability mask is a valid read-only state,
though it cannot be encoded/applied as a profile. Page creation no longer
depends on capturing settings; unavailable editors display a message and native
settings button, with automatic reconstruction when readable data returns.
Regression checks cover padded slot values and zero-capability snapshots.


### Potion preview crash and skill metadata (2026-10-10)

The 10-45-50 dump records AV 0xC0000005 at 0x92CC7A, the deliberate
native assertion null write, with SkillCoolTimeManager.cpp line 319. Stack
return addresses 0xB0C214 / 0x761BCC / 0x766AD8 match the slot-render
fallback into B0C1E0 for an absent skill reference. In 0x760AC0, an empty
kind-19 item slot with a nonzero identifier (+0x690) is treated as a skill.
Read-only item previews now clear that identifier through native setter
0x7416C0; item binding and the native item/SoX renderer remain enabled.

Macro Skills now calls query_runtime_skill_data with CGlobalDataManager at
0x117EE20, as the existing full skill-details resolver does. 0x85E7C0
returns the learned-skill manager, which is not the reference-map owner.
Names use the runtime record's localized name/key instead of the legacy
cref_skill layout. The cooldown guard now uses 0xA93DE0, the same lookup
as B0C2B0; 0xA75BD0 reads a different reference map and is not a valid
skill-presence guard. Runtime validation still requires reopening Potions,
hovering empty and populated previews, and checking learned skill names.


### Native integration, skill slots and radius (2026-10-10)

The options getter 0x883C40 returns factory key 0xF0 / CNIFMacroWnd.
Its primary vtable is 0xFE213C, with the same 0xD6BC70 child insertion at
+0x1C as the supported native menu. Only direct child controls are allowed;
archive resource-map access retains the CIF-only guard. Native page pointers
are +0x79C/+0x7A0/+0x7A4. Tabs 5/6/7 call vtable +0xCC (0x629840),
which takes visibility and mode 1/2/3, returns with ret 8, and refreshes all
native models when opening a closed editor. Profiles hides native content,
heading/description (10/11), and Save/Cancel (3/4), restoring them on native
tab selection or plugin disable. Content inherits native movement/lifetime.

0x625960 reconstructs configured skills through 0x625840 into a map keyed
by each entry's slot byte. Swapping entire vector entries keeps the same
skill-to-slot assignments, despite a changed vector order. Reordering now
exchanges IDs while preserving the destination slot keys, including gaps.
Repeated moves and invalid moves are covered by native-check regressions.
The successful 0xB554 skill branch updates active globals and its scheduler,
but does not refresh the editor maps. After confirmed saves, 0x629500 reloads
potion 0x628D80, skill 0x626390, and hunt 0x61F790. Native navigation/save
picking is gated only during pending requests, preserving the prior +0x60
pickability value (setter 0xD5DD80), separately from +0x61 visibility.

0x49AC00 converts radius choices to 300/500/700/1000 world units. Existing
distance displays use 0.1 metres per world unit, so labels are 30/50/70/100 m.
The world circle continues to use native units. Regression checks cover all
choices and invalid selections. Required game-PC checks: open Profiles,
switch back to each native tab, drag/close/reopen SRO Macro, move a skill
Down and Up repeatedly, check the native grid after each confirmation, and
select the native 100 m radius while checking the status/area labels.


### Native editor model and tab controls (2026-10-10 follow-up)

The open editor is authoritative for unsaved skill changes. CNIFMacroAutoSkillWnd
owns two MSVC maps at +3A4/+3B0 (proxy/head/count, 12 bytes each). Nodes contain
left/parent/right at +0/+4/+8, slot byte at +C, skill ID at +10, and nil byte at
+15. 626610 traverses those maps in key order, builds edited vectors at 117678C
and 117679C, copies weapon flags from +480, and derives the scheduler vector at
11767AC by testing reference +88 == 1. The derived vector accumulates qualifying
entries from both lists. Retaining the previous scheduler vector is incorrect.

626300 removes a configured slot through 625900 and clears its icon. 626020
accepts acquired-to-configured insertion; it has no configured-to-configured
swap branch. Skill order now reads the open maps, checks the displayed snapshot,
and exchanges only two existing node IDs. 6249A0 redraws configured slots from
that model without 626390/625960 reloading saved globals. Up/Down is an editor
operation, with an explicit Save order button. Returning to Auto-Skills shows
the same edits; native Cancel/reopening discards unsaved changes. Empty maps,
padding, sparse keys, reordered values, cycles, duplicate keys, count mismatch
and size limits are covered by check_macro_profiles.

Save order uses the native gather 626610, then 4A3050(category=1, changes_only=1),
the same serializer mode as 627E90/native Save. The earlier full-field save
(changes_only=0) is removed. Acknowledgement staging derives the scheduler list
from the requested entries, rather than restoring its old contents. Skill-order
confirmation does not reload unrelated native page models. Profile application
still reloads confirmed settings. Server rejection remains an explicit error;
these checks do not prove the server accepts a request in the live client.

Profiles and its sub-tabs now use CNIFTabButton (factory F9B050, constructor
423E50, size 3D8, primary vtable 10841BC). It inherits CNIFStatic, not CIFWnd;
the builder admits this specific verified class for direct controls only.
CTextBoard remains at +84. Its texture setter derives on/off/disable variants
from com_tab_off.ddj. 424870 changes appearance; 424120 additionally controls
a linked child and must not be used for our custom tabs. Mouse handler 424160
sends commands through D6A5B0, which checks the originating control's message
map before bubbling to the parent, so the existing deferred command adapter
works. Only Profiles is selected while embedded; native tabs restore normally.

Required game-PC verification: remove all configured skills without saving,
open Profiles > Skill order and confirm an empty list; add two native skills,
move Down/Up repeatedly, return to Auto-Skills and verify the same assignments;
click Save order and reopen the editor to verify persistence; change order and
use native Cancel to verify discard. Test both Attack and Support lists, sparse
slots, native tab selection, close/reopen and a server-rejected save.


### Options crash: incompatible CNIF control initialization (2026-10-10)

The exception log at 08:54:48.695Z records build PE timestamp 6AC9FC48 and
fault 00410050 with unreadable target FFFFFFFF. The matching Release DLL/map
resolve the caller chain as apply+142 -> cif_builder::create+246 ->
macro_tools::tab_button+7F -> macro_tools::tick+5B8. This occurs when Options
becomes visible and the Profiles launcher is created, before skill operations.
Repeated null faults during unwinding ultimately produce a stack overflow.

The earlier claim that +84 CTextBoard placement made CNIFTabButton compatible
with generic CIF initialization was incorrect. Primary vtable 10841BC has
406050 (no-argument null function) at slot 45, while cif_builder::set_text calls
slot 45 as a thiscall taking a wchar_t pointer. The generic builder also calls
CIF-specific font/render/layout routines. Sharing the base CGWnd child list is
insufficient to establish those contracts. Admission of CNIFTabButton and its
command exception have been removed; control creation again requires CIFWnd
inheritance. Profiles and subtabs use the previously supported CIFButton path,
with selected text color; existing game-owned tabs retain their native styling.
A complete CNIF adapter must separately verify every creation/mutation call
before native tab controls can be created. The native skill map reader, node
value reorder, explicit Save order and changes-only serializer are retained.

Build/static checks cannot reproduce live native control creation. Required
runtime check: restart with the new DLL, open each macro Options button, click
Profiles and its pages, then return to Auto-Skills and test order editing.


### Blue tab appearance through supported CIFButton (2026-10-10)

Profiles and its inner navigation now use CIFButton with explicit archive tab
images, not CNIFTabButton creation. CIFButton::SetTexture 733320 proves three
separate setters: normal 7320B0 receives CTextBoard (+84), native string_pod
and two integers (ret 24); focus 7321A0 receives CTextBoard and string_pod
(ret 1C); press 733010 receives the full CIFButton and string_pod (ret 1C).
The existing take_string transfer matches those native consuming signatures.
Normal uses com_tab_off/on.ddj according to selection; hover/press use on.
Creating without an inferred base texture avoids nonexistent tab_off_focus or
tab_off_press paths. Selection is cached, so ticks do not reload images or
interrupt hover feedback. The CIFWnd-only control creation guard is preserved.
Runtime validation: Options opens, Profiles has gray-blue unselected artwork,
cyan-blue selected artwork, and native-looking hover/press; switch repeatedly
between Profiles and Auto-Potion/Auto-Skills/Auto-Hunt and through inner tabs.


### Native page integration and render-space preview (2026-10-10)

Profiles is anchored to the right margin of CNIFMacroWnd's tab strip. The CIF
adapter copies the original game-owned CNIFTabButton's on/off resource paths
from native string fields +380/+39C, verified in 424460, rather than assuming
that generic com_tab artwork matches this archive. CNIF virtual initialization
is still excluded. The profile name has a visible frame and inset input.

Auto-Skills now has Order skills / Show slots below the assigned grid. Its
three-row ordering view covers only that grid, preserving acquired skills and
weapon/shield assignment. The configured wrapper vector at +37C contains 24
CGWnd pointers (begin +380, end +384), verified in 6249A0; bounds are read and
validated within the host before creating controls. Original wrapper visibility
is saved and restored on page switches, Cancel/close, disable and teardown.
The open and closed editor paths are separate so restoration also works after
Cancel hides Options. No wrapper is restored into a replacement editor.

Up/Down swap existing map values after full snapshot comparison. Explicit X
removal calls native 625900(this, list byte, slot byte), verified ret 8 in
626300 and its disassembly, then 6249A0 redraws the current model. Displayed
entries follow the native Attack/Buff selection at +484. List changes from
native additions/removals rebuild the view. The integrated toolbar sends no
save packets: native Save gathers the shared pending model and Cancel discards
it. The older Profiles ordering page remains available as a secondary view.

Auto-Hunt has a preview toggle beside the footer. Overlay coordinates use
CIObject render position +90, as existing HUD ESP does, and translate the
regional stored center into that same origin. Boundary segments are projected
independently rather than joining vertices across the camera's near plane.
A center marker and radius label remain visible when the full boundary is
outside the camera. Preview status distinguishes a visible boundary from an
out-of-view boundary instead of equating the toggle with successful drawing.
The configured radius is still the confirmed native value (10 units per metre).

Game-PC checks: inspect Profiles inactive/selected artwork and name input;
open Auto-Skills Order skills, select, reorder/remove and switch Attack/Buff;
add native skills then reopen ordering; Save/reopen persists and Cancel/reopen
discards; Show slots and tab/close/disable restore every native slot. Verify
30/50/70/100 m preview, walking before hunting, stored center during hunting,
camera rotation and an off-screen boundary. Build checks cannot prove these
native rendering and interaction results on the user PC.


## Native gradient preview and macro help (2026-10-10)

Reg_Draw (522490) creates CIFConsoleObj through CEntityManager D5C8D0,
class descriptor 1176FC8. Our preview owns a separate registered object;
it never changes the console object's global 117700C. Native 524D60 initializes
region +164 and invokes 521A60 with ECX=this, center pointer and float radius
(RET 8, confirmed at 521D24). This builds the same eight-vertex gradient walls
and buffers rendered by 54DEB0. Geometry uses local region coordinates and
metres times ten. The rectangle visualizes hunting bounds; it does not change
the native hunting radius/rule. Rebuild only after center/radius/region changes.
D5C410 removes the object, guarded by manager identity and its +24 registry
entry; remove before device reset and abandon pointers after engine teardown.

Skill cooldown metadata now follows native 749180: descriptor pointer +198,
duration DWORD +8 in milliseconds, instead of the unrelated +550 field.
A missing descriptor remains zero, which is valid for skills with no cooldown.
Custom skill previews use CIFSlotWithHelp kind 73, storing skill ID via 749180;
76CD60 routes that kind into the full native 75C8A0 skill tooltip. Native
configured kind 216 has no help dispatch and plain images have no skill binding.
Potion previews stay kind 19, use owned deep copies of a matching inventory
item where available, and enable picking for hover while keeping drag disabled.
Profile name uses a 30-pixel panel and thin border, avoiding the full window
frame's minimum-height corner artwork.

Runtime checks on the game PC: hover both compact and Profiles skill icons and
potion icons; compare cooldown with the native skill tooltip; toggle hunting
preview, cross a region boundary, stop hunting, and reset the display. Ensure
native Reg_Draw can still be independently toggled and profile text does not
overlap the label or summary. These native runtime behaviors cannot be exercised
by the local regression executable.


## Native layout and Save without closing (2026-10-10)

IDA GUI confirms 629450 compares native Save ID 3 and Cancel ID 4, gathers
6289D0 (potions), 626610 (skills) and 61F6E0 (hunt), then sends changes-only
7554 requests and calls Show(0,0). The extension hides/restores the original
Save control and places a native CIFButton at its exact bounds. Its queued
callback gathers the same three editor models into a validated profile and
uses our existing serial acknowledgement path, omitting Show(0,0). It keeps
the editor visible and blocks native navigation until the reply is observed;
Cancel and the window close button keep their native behavior.

61F8F0 resolves the unused fourth right-hand row below Auto-Pickup via the
native label at hunting-page +38C and hidden checkbox +390. Our transparent
row container and CIFCheckBox attach to that actual row parent, so native
scrolling/clipping applies. The preference is local configuration only, with
no new server setting or reuse of the native row's reserved state byte.
CIF child insertion supports CNIFWnd parents through their inherited CGWnd
child list, without treating them as CIF resource-section owners.

The ordering toggle moves into the equipment row beside Shield. It uses
client-contained ub_up_arrow.ddj and ub_down_arrow.ddj child images over a
native button, leaving hover and click input on the button. No icon-font
installation or loose font file is required. Profiles no longer draws a
full-size background panel over the native content frame; its transparent
page and controls use the existing frame/background.

Game-PC checks: tick Show hunting area below Auto-Pickup and scroll the
settings list; Save each native tab and confirm the window remains visible
and server-confirmed values persist; Cancel still discards pending edits;
toggle ordering beside Shield and compare native slots and the shared list;
switch Profiles/native tabs and disable Macro Tools to verify native Save
and frame content are restored.


Startup regression: the 2026-10-10 cleanup edit inadvertently called
clear_native_tools() from inside clear_native_tools(destroy=true). Startup
reset reached this branch and overflowed the stack before leaving the banner.
The matching exception log ends with FIRST-CHANCE stack overflow. Restored the
intended restore_slots()/clear_order() calls. Project validation now checks
these three native cleanup routines for direct recursion; the guard rejects
the broken source and passes after the correction. No banner code was changed.


Macro layout refinement (2026-10-10): Profiles uses the available content
width, evenly spaced slot buttons, a dark bordered name input, aligned
actions, and a bottom status line. The native description-strip decorations
are hidden by bounded child geometry while the custom page is open and their
previous visibility is restored when leaving. The outer native frame remains
visible; no opaque masking panel is added. The ordering toggle now sits at
the right of the Skills to Use title bar, above the equipment row.
Release build, all 30 native checks, and deployment checks passed. Game-PC
verification still needs tab switching, name-field focus/editing, and the
arrow toggle placement on both attack and buff pages.


## Native macro drag enhancements (2026-10-11)

- `626020` is the skill page drop callback (`thiscall`, three stack arguments, `RET 0Ch`). Its original branches accept bag items (kind 70) and acquired skills (215), but neither equipped items (71) nor configured skills (216).
- `406580` dispatches the drop to the hovered control/parents, then clears drag capture through `D5DE20(0)`. `D5DE20` calls the captured source's virtual `+68`; `741520` forwards it to `626300` (`RET 4`), which erases the configured skill. The enhancement consumes exactly this cleanup after an in-grid drop. Dragging outside the grid retains native removal.
- Occupied skill drops exchange IDs in existing map nodes. Empty drops relocate the key through native `625900` / `625840`, retaining all other assignments and checking the resulting map. Changes remain in the native editor until Save, with Cancel retaining its original behavior. Both attack/support use the selected native list.
- `6249A0` (ECX page, no stack arguments) resets and redraws slots. Its count-based condition omits sparse keys; the render hook fills all visible configured keys with native slot icon/ID setters. Native scroll row at page `+3CC -> +384` establishes the first visible key.
- Equipped-item drops validate the source against equipment `78BD10`, resolve the item through `78BAD0`, and retain native `4992D0` weapon / `499310` shield and two-handed checks. Binding indices 0..12 are written through `6203B0` (`RET 0Ch`); no unequip or inventory-movement request is sent. Existing rendering and equipment-change handling already understand these indices.
- Drop, cleanup and render detours use hook-call scopes and a hook group removed at shutdown. New edits are gated by Macro Tools availability, pending saves and active skill/hunt modes.
- Local checks cover occupied/empty/same-slot/repeated drops, sparse slots, full 24-entry maps, and invalid/duplicate-key rejection. In-game verification is still required for mouse dispatch, equipped-item assignment, Save/Cancel and reconnect persistence.
