# Silkroad Client Extension (`ext_client`)

Modern C++20 extension DLL for the Silkroad Online client (`sro_client.exe`).
Uses native game SDK wrappers for engine operations, with explicit hook ownership and shutdown barriers for the interception points the extension needs.

Native map, navigation, teleport and NPC research starts at
[the world-systems reference](docs/native-world-systems.md). It links verified
function flows, binary fingerprints, offline catalogues and remaining unknowns.

---

## 1. Quick Start & Build Workflows

Build with Visual Studio Desktop C++ workload (MSVC toolset v143/v145), 32-bit x86 target:

```powershell
# Build Release with full validation checks
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release -Check

# Quick Debug build
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Debug

# Quick Release build
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release
```

Output binaries:
- `../Output/Release/ext_client.dll` & `ext_client.pdb`
- `../Output/Checks/client_checks.exe` (automated test suite)

Builds validate sources, headers and Visual Studio folder assignments. Normal builds deploy and verify the DLL in both game directories; `-Check` also runs native and build-tool regressions. `-NoDeploy` is available only for explicitly requested local-only builds.

### Client module boundaries

- `sdk/game/c_skill_manager.hpp` declares the skill interface and value types; `c_skill_manager.cpp` contains native calls, guarded reads and localization. Verified game addresses and calling conventions stay in the SDK.
- `plugins/target_window/target_window_plugin.cpp` handles target overlays, window navigation and lifecycle. `native_inspector.cpp` prepares inventory/skill display snapshots; `skill_details_inspector.cpp` owns the searchable detailed skill view.
- `render/game_ui_skin.cpp` draws the native artwork and layout. Display snapshots own strings and values, without retaining item pointers. Inventory and skill data refresh every 250 ms, with immediate refresh for changed player, page, selected mastery, SP or level. Gold reads directly each frame. Inventory mutations can take up to 250 ms to appear.
- `utils/exception_diagnostics.cpp` captures bounded first-chance fault reports independently of normal logger mutexes. Its small header exposes the interface; reports append to `ext_client.exceptions.log`.
- `utils/refresh_gate.hpp` bounds display-data rebuilds. `utils/string.hpp` provides shared integer grouping that handles signed minimum values.
- `plugins/title/location_sync.cpp` owns login indicator refresh and session state. It reads a server-list snapshot once per refresh and resolves each country's native ping once per pass. `location_history.hpp` preserves flags and briefly retains pending ping results by server name.
- `render/skill_grid.hpp` indexes skill cells in one pass, preserving highest-level selection and first-occurrence ties. The skill renderer clips rows outside the viewport; index pointers are used only within the current frame.
- **Window & Object Inspector**: open `Developer Suite -> Window & Object Inspector`, select Windows or World objects, then click **Scan selected list**. Opening the tab performs no scan; automatic rescans are off by default (optional 5-second interval after completion). Enumeration advances only while the tab is drawn, with a cooperative 1 ms / 32-object limit per frame and separate bounded search-index work. A single native call may exceed the target; the panel reports last/peak scan-slice times. F8 inspects just the hovered control without scanning either registry. Search class, text/name, address, `id:`, `uid:`, and `ref:`; navigate parent/child links. Full memory is captured only with **Read memory** or an explicit address probe. Enumeration is bounded to 8192 entries per registry and reports unreadable/truncated scans. Address probes read at most 128 bytes and parse static RTTI without invoking virtual functions. Unloaded objects cannot be enumerated.

The native regression suite covers refresh invalidation, timing boundaries, integer limits, and fault diagnostics. Frame-time improvement and native window behavior require in-game testing on the user PC.

### Inventory Search and Tools

Open inventory and click **Search** in the framed **Tools** dock to the left. The dock follows
the inventory, aligns with its top and bottom, and moves to the right if there is no room on
the left, leaving all three native
page tabs free. A native Craft icon button stays at the top-left of the inventory
caption, using its archived 20px artwork and matching the close button's vertical center. It collapses and expands Tools, keeping the same location whether Tools
is open, collapsed, or docked on the opposite side. Collapsing closes Search and
restores native slot effects, and both controls hide with inventory. Clicking Search
widens Tools and shows its query, type filters and results directly in the body
below the selectors, without an extra inset border. Closing Search returns
Tools to its compact width. Free-slot counts are inside Search, below its results,
and are hidden when Search is closed. Search and Sort use transparent native CIFWnd content pages inside the gold Tools frame.
Type part
of a localized item name. Clear removes the query; Enter, Escape or clicking outside
the field returns input to the game. Moving the pointer outside keeps keyboard focus,
and text-selection drags can extend beyond the field.

Case-insensitive UTF-16 matching covers all bag pages. The results show
Items (occupied matching slots/stacks) and Quantity (total units in those stacks),
with page 1/2/3 match counts combined in the same centered line when a filter is active.
The Search panel has All, Equipment, Consumables, Pets, Other and Quest filters beneath
the input, based on native TypeID families. A type filter combines with the text query;
Clear resets both. Closing Search restores the unfiltered view. Consumables includes
the game's expendable family (potions, scrolls, ammunition and other supplies),
excluding quest/event collection subtype 9, which appears under Quest. Fellow equipment appears under Pets. Type/name sorting
places Quest after all other categories and before empty slots. Search
category is independent of native quantity/stack decoding.
Free-slot counts appear only inside Search: total free slots and three per-page free/capacity values share one compact bottom row; locked slots are excluded. A partially unlocked page uses its
actual capacity, and unreadable inventory snapshots show Unavailable.
Counts refresh every 250 ms, including stack changes with unchanged reference IDs.
Native quantity decoding uses CSOItem +0x9C and the reference stack limit at +0x1C0
(9DA110 / 76C350); equipment, pets and timed expendables count as one item. Occupied nonmatching
slots use the native ghost effect that equipment applies to a duplicated weapon in
its shield slot (78F5D0 -> 741940, +0x6E4; 760AC0 renders int_effect.ddj).
Matches and empty slots keep their normal visuals. The previous effect is restored
when an item changes, matches, or search is cleared/closed/disabled. No foreground
masks cover tooltips; native item pointers, slot positions and input handlers remain
unchanged. Edit readback uses the live UTF-16 buffer (+0x549C, length +0x468)
rather than waiting for the CTextBoard display cache to update.

Enable/disable it in **Interface & Tweaks -> Inventory Search** or Plugins
Manager. The enable preference is saved; search text resets on character/process
changes. Closing inventory closes the search panel. The index refreshes every
250 ms while inventory is open, immediately on opening a tool or page changes;
unchanged reference IDs reuse cached names. Effect updates validate current item
references and slot identity. Work is bounded to 96 indexed items and native slot states. No new
global hooks or external assets are introduced.

The v234 layouts were checked in IDA: `CIFInventory` vtable `0xFFD46C`,
constructor `sub_7963E0`, allocation `sub_7964F0`, page selection `sub_793D30`;
items `+0x3A8`, slots `+0x3B8`, page `+0x3D4`, 32 slots per page. Native edit
cleanup follows `sub_70DD00`: restore the game HWND, transfer the active input
owner (`0x13BAFA0`) with `sub_D5DD00`, and release only its own keyboard focus
(`0x13BAFA4`, `sub_D5DE20`) or capture (`0x13BAF9C`, `sub_D5DCD0`).
Tests cover Unicode matching, page counts, move/remove/reset, malformed
arrays and live first-input readback with an empty display cache. On the game PC, verify the Search toggle, typing, Enter/Escape, clicking
other controls after typing, text-selection dragging, item drag/drop, all pages,
inventory movement/closing, screen-edge docking and plugin disabling.

### Storage and Supplies

Tools has one navigation row: Search, Sort and Supplies, above a native divider.
The last selected page and collapsed state are saved and restored when inventory reopens
or the client restarts. Restoring Sort never restarts an inventory operation.
**Supplies** tracks up to six exact consumable templates across unlocked inventory pages.
Choose browses name-filtered consumables with native icons and hover details; Select fills the exact item name before Track.
Enter a specific item name, set a minimum quantity, and click Track to add or update it.
Red rows and the Supplies count identify stock below the minimum; X removes tracking.
The existing extension settings save exact item IDs and minimums. Counts continue refreshing
while inventory is closed, and quest items are excluded from supply matching.

Inside **Supplies**, **Show monitor / Hide monitor** toggles a separate movable native window, visible while inventory is closed.
It shows native item icons with hover details, current quantities and minimums; low stock is red.
The close button hides it until reopened from Supplies. Visibility and position are saved.
Counts and labels refresh at most every 250 ms, or immediately after inventory updates.
The monitor counts inventory supplies only.

**Loot is paused** until both ordinary and pickup-pet collection can be tracked reliably,
including dropped items picked up again. Its selector and pickup accounting are disabled.

For **personal Storage Search**, open storage and click the Craft icon in its caption.
The native companion searches all unlocked 30-slot storage pages, shows counts per page,
and dims occupied nonmatches through native slot effects. Use the game's page navigation;
empty slots and tooltips keep their native behavior. Guild and item-mall storage are separate
containers. See [implementation and validation notes](docs/inventory-utilities-design.md).

### Inventory ordering

Click **Sort** beside Search in Tools. Select **Current page** or **All pages**,
then **Type / name** to group ordinary items or **Combine / pack** to combine compatible stacks and fill gaps while
preserving the remaining item order. Progress and **Stop** appear in the same native pane.
Stop keeps completed moves; an already-sent move can finish. Special pet and timed
items stay in place. Equipment and locked slots are excluded. Type/name sorting keeps stacks separate;
Combine / pack respects native stack limits and matching binding/expiry metadata.

The sorter uses the native movement dispatcher and existing packet events, waiting
for each server confirmation, matching inventory update and cleared native pending
state. It stops on rejection, timeout or unexpected inventory changes. Switching
tools, collapsing or closing inventory also stops scheduling. No additional hooks.
See `docs/inventory-sort-design.md` for the verified v234 call/response contract.
The 28 native checks include 10,080 sorting cases; runtime verification still
requires the game PC. Start with Current page and verify quantities and Stop.

### Deployment
`build.ps1` automatically stages, copies and SHA256-verifies `ext_client.dll` in
`Z:\E\Workspace\Silkroad\RIGID_v234` and `C:\Users\alpka\Desktop\Game\debug`.
A missing target or failed replacement is a build failure. It can rename an
in-use DLL to `ext_client.old.dll` before installing the prepared replacement.
Restart the game to load the new DLL; replacing the file does not reload it in
an already-running process.

See [client architecture and cleanup audit](docs/client-audit.md) for ownership,
layout, changes, verification coverage and runtime checks.

---

## 2. Directory Structure & Architecture

```
sro_ext_client/
â”œâ”€â”€ 10-Library/                  # Third-party libraries (ImGui, MinHook, version proxy)
â”œâ”€â”€ 20-Program/
â”‚   â”œâ”€â”€ core/                    # Engine core: plugin manager, config, event dispatch, detours
â”‚   â”‚   â”œâ”€â”€ hooks/               # Detour definitions (client_hooks, d3d_hooks, network_hooks)
â”‚   â”‚   â”œâ”€â”€ config.cpp/.hpp       # Thread-safe configuration manager (atomic snapshots & debounce)
â”‚   â”‚   â”œâ”€â”€ event_bus.cpp/.hpp    # Event dispatch and callback snapshots
â”‚   â”‚   â””â”€â”€ plugin_manager.cpp/.hpp # Plugin lifecycle registry
â”‚   â”œâ”€â”€ plugins/                 # High-level gameplay/UI features (completely decoupled)
â”‚   â”‚   â”œâ”€â”€ assert/              # Bypasses fatal assertion aborts on packet overflows
â”‚   â”‚   â”œâ”€â”€ character_select/    # Logout time elapsed formatting & deco animation trigger
â”‚   â”‚   â”œâ”€â”€ hud_customizer/      # In-game HUD promo/guide visibility toggles
â”‚   â”‚   â”œâ”€â”€ net_log/             # Comprehensive packet inspector, filter, and hex viewer
â”‚   â”‚   â”œâ”€â”€ quest/               # Fallback dummy definitions to prevent missing-quest crashes
â”‚   â”‚   â”œâ”€â”€ target_window/       # Special mob target window HP% overlays & rank icons
â”‚   â”‚   â”œâ”€â”€ title/               # Login screen layout, custom DDJ background, logo alignment
â”‚   â”‚   â”œâ”€â”€ version_check/       # Loading screen banner and camera controls
â”‚   â”‚   â””â”€â”€ welcome_msg/         # Customizable notice messages
â”‚   â”œâ”€â”€ render/                  # DirectX 9 ImGui integration, overlay render loop & menus
â”‚   â”œâ”€â”€ sdk/                     # Strongly-typed reverse-engineered game engine views
â”‚   â”‚   â”œâ”€â”€ game/                # Game world, entities, controllers (CEntityManager, CICPlayer, etc.)
â”‚   â”‚   â”œâ”€â”€ net/                 # Packet streams & net engine (cmsg_stream_buffer, packet_builder)
â”‚   â”‚   â”œâ”€â”€ process/             # Game states (CProcess, CPSTitle, CPSCharacterSelect, CPSSilkroad)
â”‚   â”‚   â”œâ”€â”€ render/              # CGInterface and gfx rendering singletons
â”‚   â”‚   â”œâ”€â”€ runtime/             # RTTI helpers, class identification, memory validation
â”‚   â”‚   â”œâ”€â”€ types/               # POD structures, offsets, packed times, math structs
â”‚   â”‚   â””â”€â”€ ui/                  # Native UI hierarchy (CGWnd, CIFWnd, CIFStatic, CIFGauge, etc.)
â”‚   â””â”€â”€ utils/                   # Memory offsets, STL helpers, logging, hooking macros
â””â”€â”€ tests/                       # Unit and integration test suite (client_checks)
```

---

## 3. Native Engine Hierarchy & Object Model

The Silkroad client engine is written in C++ (MSVC 2003/2008 ABI) and makes extensive use of multiple inheritance and custom STL structures.

### UI Widget Hierarchy
All widgets derive from the engine's root UI classes:

```
CGWnd (Root base widget: bounds, visibility, children, message routing)
  â””â”€â”€ CIFWnd (Interface widget base: UI resource map @ +0x1C4)
        â”œâ”€â”€ [CTextBoard] (Secondary base via Multiple Inheritance @ +0x84: textures, text rendering)
        â””â”€â”€ CIFStatic (Label / static text control: text formatting, fonts, colors)
              â”œâ”€â”€ CIFGauge (Progress / HP / MP bar: displayed fill @ +0x394, target fill @ +0x398, speed @ +0x3A0)
              â”œâ”€â”€ CIFButton (Clickable buttons)
              â””â”€â”€ CIFDecoratedStatic (Icon-bearing labels, promo icons)
```

### Process / Game State Hierarchy
The client transitions between major game states via `CProcess`:

```
CGWnd
  â””â”€â”€ CProcess (Game state manager: message queue, threads, network state)
        â”œâ”€â”€ CPSLogo (Intro logo playback)
        â”œâ”€â”€ CPSTitle (Login screen, server selection, credentials)
        â”œâ”€â”€ CPSVersionCheck (Patching, loading banner, intro camera)
        â”œâ”€â”€ CPSCharacterSelect (Character selection slots, 3D character preview entities)
        â”œâ”€â”€ CPSCharacterCreate (Character creation screens: China / Europe)
        â””â”€â”€ CPSSilkroad (Main in-game world state: entities, world, rendering)
```

### Important Game Singletons
| Singleton | Pointer Address | Class Name | Responsibility |
| --- | --- | --- | --- |
| `CGInterface` | `0x013BAE3C` | `CGInterface` | Root in-game UI manager; controls all HUD children and promo guides |
| `CControler` | `0x013BAE38` | `CControler` | Active process/state controller (`get_active_child()`) |
| `CEntityManager` | `0x013BAE28` | `CEntityManager` | Global world entity registry |
| `CEntityManagerClient` | `0x013BAE24` | `CEntityManagerClient` | Client local player & spawned character cache |
| `CTextStringManager` | `0x0117EDA8` | `CTextStringManager` | Client string table lookup (`UIIT_*`, `UIOT_*`) |
| `SWorld` | `0x013AB480` | `sworld` | World terrain, sight range, graphics options, render pipeline callbacks (vt @ `0x01044524`) |

---

## 4. Key Subsystems & Native Implementation Guidelines

### A. Promo & Guide Icons (HUD Customizer)
- **Engine Design**:
  - `CGInterface` manages UI children via child IDs.
  - Child ID `0x01` is `main_hud`.
  - Child ID `0x9D` is the right-hand **alarm strip** (`CAlramGuideMgrWnd`).
  - Child ID `0x9E` is the **guide host** (`CIFGuideHost`), which holds promo shortcut icons.
- **Rule - NEVER poke internal slot memory**:
  - Do NOT modify `alram_data[0..7]` slots or poke raw bytes at `0x584/0x58C/0x5AC`. Poking inactive slots without an item ID causes a null-pointer dereference in `sub_739A80`.
  - Do NOT hook `sub_7390B0` (`create_guide_icon`) to block creation by returning 0, as this corrupts widget unhiding.
- **Correct Native API**:
  Call the native `CGInterface` guide methods directly:
  - `show_magic_lamp_guide(bool)` (`0x008844C0`)
  - `show_daily_login_guide(bool)` (`0x008844F0`)
  - `show_facebook_guide(bool)` (`0x00884720`)
  - `show_web_item_alarm_guide(bool)` (`0x00883500`)
  - `show_macro_guide(bool)` (`0x00884170`)
  These native functions safely invoke widget allocation (`sub_7390B0`), positioning (`sub_738DF0`), or removal (`sub_7393D0`).

### B. Character Select & Animations
- **Logout Time Elapsed**:
  - The client natively parses the character's last logout time into `pcinfo_ui` at offset `+252` (`0xFC`), accessible via `pcinfo_ui::get_packed_time()`.
  - Do NOT intercept or manually deserialize network packet `0xB007`. Always read `character->get_packed_time()`.
- **Greeting / Emotion Animation**:
  - Character preview models are `cic_deco_character` entities.
  - Animations are triggered via `cic_deco_character::play_animation` (`0x00A90750`).
  - Animation `0x32` corresponds to `ANI_EMOTION01` (greeting wave).
  - Always introduce a brief delay (~20 frames via `EVENT_ON_CHAR_SELECT_UPDATE`) after slot selection before firing the animation to allow the 3D entity geometry and animation controller to settle.

### C. Target Window & HP Gauge
The root `CIFTargetWindow` is native resource child `0x10` of `CGInterface`
(vtable `0x010053AC`, size `0x394`). Its target entity ID is at `+0x378`;
`+0x374` is a reference ID. The HP-bearing children are CommonEnemy at `+0x37C`,
SpecialMob at `+0x388`, and custom NPC at `+0x38C`. These child classes have their
own layouts: target ID `+0x374`, name label `+0x378`, HP gauge `+0x37C`.
Use `root->hp_panel()` / `root->hp_gauge()` to select a visible, matching child.
The root's child pointer must never be interpreted as a gauge pointer.
`CGInterface+0x3B8/+0x3BC` are floating gauges, not target roots.

`cif_gauge::get_current_percent()` reads the displayed fill at `+0x394`;
`get_target_ratio()` reads `+0x398`. Hidden native bars do not receive HP text.
Player/job panels without a native HP bar remain without an HP percentage.

Target HUD settings stay in **In-Game HUD & Visuals -> Target HUD**, with
HP percentage and distance controls. Distance is right-aligned inside the
native frame's bottom level/rarity row and follows the window when moved.
The extra detail panel and packet-derived
Target-of-Target indicator have been removed. Older saved options for those
features are ignored on load and omitted when settings are saved.
**Developer Suite** contains **3D World ESP & Radar** and **Equipment Inspector**.
The inspector has independent plugin ownership and keeps the existing saved
`target_window.show_equipment_inspector` setting. Open Character, Inventory,
Skill, or **Inspect Selected Player** from its developer tab.

The root/resource path and layouts were checked in the v234 IDA database on
2026-10-08: `sub_868030`, `sub_7E6A50`, `sub_7E6B60`, `sub_7E8090`,
`sub_7E8EB0`, `sub_56CA10`, and gauge update `sub_70E9D0`. Synthetic native
layout checks cover ordinary/special/custom HP selection, stale targets,
hidden bars and displayed/target fill separation. Test visible HP percentages
on ordinary and special mobs on the game PC after restarting the client.

### D. World & Intro Render Pipeline (`SWorld`)
- **Singleton**: Global instance at `0x013AB480` (`sworld::instance()`, vt @ `0x01044524`).
- **Lifecycle & Intro Camera**:
  - During `CPSVersionCheck`, Silkroad sets up the intro render pipeline by registering stage callbacks into `SWorld`.
  - Virtual method slot 42 (`0xA8`, `sub_B5CA50`) sets the global callback function (`dword_13AB450`), encapsulated cleanly as `world->set_render_callback(...)`.
  - The intro render stage callback function resides at `0x0094D050` (`sworld::intro_render_stage_callback()`).
  - Plug-ins MUST call `world->set_render_callback(sworld::intro_render_stage_callback())` rather than manually manipulating raw `vtable[0xA8]` or using placeholder structs.

### E. Player & Entity Subsystems
- **Local Player**:
  - Pointer stored at `0x01199114` (`g_pPlayer`, accessed via `cic_player::local()`).
  - Gold is globally tracked at `0x0119B610` (`qword_119B610`, 64-bit uint).
  - Packet unpacker `sub_B37E30` unpacks:
    - Level (1 byte) @ `+0xA14`
    - Exp (8 bytes) @ `+0xA18`
    - SP (4 bytes) @ `+0xA20`
    - Stat points (4 bytes) @ `+0xA28`
    - HP (4 bytes) @ `+0x554`
    - MP (4 bytes) @ `+0x558`
  - Access these strictly through the typed SDK wrappers on `cic_player`.


---

## 5. Development Principles & Code Standards

1. **Native Engine Path Over Dirty Hacks**:
   - Always decompile the target game routine in IDA Pro via MCP before writing hooks or modifications.
   - If the game already provides a native function, singleton accessor, or structure field, use it directly.
2. **Encapsulation in `sdk/`**:
   - Plugins MUST NOT contain raw memory offsets (`field_at<T>`, `reinterpret_cast<void*>(ptr + 0x...)`).
   - All reverse-engineered game structures, member variables, and functions must be declared in `sdk/`.
3. **Hook Safety & Lifecycle**:
   - Every detour function MUST instantiate `ext_client::utils::hook_call_scope active_call;` as its first statement.
   - Avoid double-hooking high-level callers and low-level callees simultaneously.
4. **Project Inventory Consistency**:
   - Whenever adding a new `.cpp` or `.hpp` file, add it to both `ext_client.vcxproj` and `ext_client.vcxproj.filters`. The automated build system verifies that all project files match disk contents.
5. **Thread Safety**:
   - Engine callbacks and ImGui rendering run under the core event dispatch mutex.
   - For configuration, use `config::data()` under the mutex and `config::runtime()` for lockless cross-thread reading.
6. **Class Standardization & Skeleton**:
   - Follow the local [SDK guide](20-Program/sdk/README.md): native metadata, inheritance, const-correct accessors, and confirmed engine calls.


### Creating native game windows

`cif_builder` creates engine-owned windows and controls using the native
factory. `window` uses `CIFMainFrame`, including its stock caption, close button,
`CIFDragableArea`, and background tile. `panel` uses `CIFNormalTile` for opaque
fill. `frame` uses window-border artwork; do not use it as an input background.
Layout/text live in the DLL; all artwork comes from the existing game archive.

```cpp
#include "sdk/ui/cif_builder.hpp"
#include "sdk/render/cg_interface.hpp"
#include "core/event_bus.hpp"

// Run on the game UI thread after is_ingame_hud_ready().
ext_client::core::event::plugin_owner_scope owner("my_plugin");
auto* root = cif_builder::window(
  reinterpret_cast<cgwnd*>(cg_interface::get()), 91000,
  {100, 80, 360, 220}, L"My window");
if (root) {
  auto* action = cif_builder::button(root, 10, {120, 170, 110, 24}, L"Apply",
    [](cgwnd* button, int id, void*) { /* native command, safely delivered at UI tick */ });
  if (action) cif_builder::set_visible(root, true);
  else cif_builder::destroy(root);
}
```

IDs `0`, `1`, `2` within a MainFrame are its native title, drag area, and close
button; `window_background_id` identifies the builder's fill. Custom IDs must be
unique among siblings. `find(root, id)` uses the engine's child hierarchy. Stock
chrome is tracked too: `set_enabled(find(root, 2), false)` disables the close
button; `set_draggable(root, false)` disables caption dragging. Font, alignment,
and color setters on a MainFrame target its native title label.

| Control | API | Artwork |
| --- | --- | --- |
| Window | `window` | Native MainFrame, caption/close/drag, body fill |
| Background | `panel` | Single DDJ tiled by `CIFNormalTile` |
| Border | `frame` | Eight-part frame prefix |
| Text | `label` | Native static text; click through by default |
| Button | `button` | Native hover/press/disabled handling and sounds |
| Text input | `edit` | Native keyboard/IME input; add a `panel` behind it |
| Checkbox | `checkbox` | Native built-in checkbox resource and toggle |
| Image | `image` | Static DDJ image |

Use `set_bounds`, `set_visible`, `set_enabled`, `set_texture`, `set_font`,
`set_color`, `set_alignment`, `set_style`, `set_text`, and `set_checked` to control
appearance/state after creation. `get_text`/`is_checked` read values. Bounds are
parent-relative for both creation and `set_bounds`; native `cgwnd::set_position`
uses screen coordinates. MainFrame resizing also updates its title, close,
caption area and fill; custom child layout remains under your control.
Alignment values are start `0`, center `1`, end `2`; colors use native
`0xAABBGGRR`. Non-button/non-checkbox `set_enabled` changes native pickability.
For less common registered `CIFWnd` classes use `control_desc` and the typed SDK.
Animated style `0x200` is rejected because no animation descriptor is supplied.
`load_section` optionally reads existing archive resources; loaded controls are
not automatically tracked by this builder.

The UI builder installs **no global dispatcher or destruction detours**. Engine
creation, layout, tiling, dragging, hit testing and commands run natively. The
necessary callback/lifetime adapter overrides only the primary virtual table of
builder-owned instances: destruction slots and, for controls with a callback,
the native message-map getter. It preserves the original RTTI and inherits the
native map. All other game objects and executable code remain untouched by this
UI layer. This is instance-level subclassing, not a hook-free implementation.

Commands use a bounded preallocated queue (256 pending events). They are delivered
at the next UI tick so callbacks may safely destroy controls after the native
button handler has returned. Disconnecting/replacing a callback invalidates its
queued commands; disabled owners and destroyed controls receive none. Teardown
cancels pending commands. Commands queued by a callback wait for the next tick,
and recursive delivery is ignored. If a callback throws a C++ exception, the
active batch releases its control references and is not replayed. The UI tick
logs the failure and keeps the exception from escaping into the game.

Disabling an owner hides its root window. Per-tick work examines custom roots
and pending events, not the entire control tree or every game message. Teardown
restores native tables before core callback draining and leaves hidden objects
game-owned. If another extension has replaced one of these tables, teardown
refuses DLL unload rather than leaving callable DLL pointers behind.

All mutation/read helpers must be used on the game UI thread and accept live
builder-managed controls, including the tracked caption, drag area and close
button. Mutators reject null or detached controls. Native class descriptors are
cached at attachment; unchanged visibility updates avoid native capture work.
The dispatch mutex serializes teardown but does not make native controls safe to
access from arbitrary threads. Keep pointers until removal and use `is_alive`
before dereferencing cached controls. Remove with `cif_builder::destroy`,
never C++ `delete` or the scalar destructor. Recreate windows when the HUD changes.
Native caption dragging follows the engine's positioning behavior. Callback
registration consumes the custom command; leave the stock close button unbound
to preserve its built-in close behavior.

Local checks cover compilation, inventory, native-table boundaries, RTTI,
instance isolation, message-map ABI and existing regression checks. Command
queue checks cover capacity, FIFO order, next-tick/reentrant delivery,
cancellation during a callback, exception recovery and reference cleanup.
On the game PC verify solid fill/no caption strips in the body, stock title/close,
typing, checkbox state, Apply/Reset, dragging/release, repeated hiding/showing,
callback-driven removal/recreation, disable/re-enable, logout/login, and DLL
unload while the window is open. Visual output and frame time require in-game
verification.

The v234 class hierarchy, naming, native call evidence, and ImGui imitation limits
are documented in [native UI toolkit reference](docs/native-ui-toolkit.md).


### Native Macro Tools

Open native SRO Macro Options and click **Profiles** beside Auto-Hunt, or use
Extensions > Interface & Tweaks > Macro Tools. The embedded page provides four named character
profiles, a movable status monitor, numeric potion thresholds and item stock,
attack/support skill ordering with cooldowns, and a hunting-radius preview.
The status monitor position and last tools page persist in client settings.

Capture a profile after saving native settings. Turn all macro modes off and
select Profiles before applying it. Changes use the native server save and
wait for confirmation per category; applying never starts a mode. If a later
category fails, earlier confirmed categories remain applied. Native item
selection, weapon bindings and return/repair/revival options remain in the
game's Options. The status monitor refers to the game system message for exact
stop reasons. See [verified native macro evidence](docs/native-macro-analysis.md)
for the contracts and runtime verification limits.
