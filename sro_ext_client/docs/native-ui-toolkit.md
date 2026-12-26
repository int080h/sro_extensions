# v234 native UI toolkit reference

Analysis target: `sro_client.exe`, 32-bit image base `0x400000`, IDA database
`C:\Users\alpka\Desktop\Game\debug\sro_client.exe.i64`. Evidence below comes
from class registration, virtual tables and decompiled call paths. Addresses
are build-specific; this does not claim portability to another client version.

## Naming and hierarchy

Native classes retain their original `CIF*` identifiers in `k_class_name`.
C++ views/files follow the existing SDK snake-case convention. `cif_builder`
is our creation/lifetime facade, not an original game class. The old
`interface_builder.hpp` remains an alias for compatibility.

| Native class | SDK view/file | Base | Registered native size | Registration evidence |
|---|---|---|---|---|
| CIFWnd | cif_wnd.hpp | CGWnd + CTextBoard | 0x374 | FA8770 |
| CIFStatic | cif_static.hpp | CIFWnd | 0x394 | FA85A0 |
| CIFButton | cif_button.hpp | CIFStatic | 0x3E8 | FA8800 |
| CIFEdit | cif_edit.hpp | CIFStatic | 0xB4B0 | FA7BF0 |
| CIFCheckBox | cif_check_box.hpp | CIFWnd | 0x378 | FA8880, constructor 733710 |
| CIFDragableArea | cif_dragable_area.hpp | CIFWnd | 0x384 | FA9800 |
| CIFTileWnd | cif_tile_wnd.hpp | CIFWnd | 0x7B8 | FB1B20 |
| CIFFrame | cif_frame.hpp | CIFTileWnd | 0x7B8 | FB19B0 |
| CIFNormalTile | cif_normal_tile.hpp | CIFTileWnd | 0x7B8 | FB1A90 |
| CIFMainFrame | cif_main_frame.hpp | CIFFrame | 0x7C4 | FB1A10 |

Views contain no copied game allocation and must never be instantiated with
`new` or freed with `delete`. Size constants describe native objects, not C++
`sizeof` these field-access views. The native factory creates actual objects.

## Creation, ownership and commands

- `D62410`: CGWnd factory attaches native child and global registry entries.
- `D614F0`: recursive native removal handles children, OnDestroy and registry.
- `407E50`: lookup by assigned sibling ID at CGWnd +0x34.
- `D5A2B0`, `D5A540`, `D5A2F0`: message maps inherit a base map. Entry size is
  40 bytes; signature 2 passes the control ID to a native thiscall handler.
- Our per-instance adapter preserves RTTI and the entire primary virtual table.
  No game dispatcher/destruction function is detoured. Click handlers are
  deferred until native mouse handling returns, so removal from callbacks is safe.
- `CIFButton` mouse handling at `732BC0` captures on press and emits the default
  command after release inside the button. Enabled byte is +0x3E4; `732920`
  releases capture when disabling and selects the disabled text/texture state.
- `CIFCheckBox` loads existing `resinfo\ifcheckbox.txt` at `733A30`. Checked
  byte is +0x374; enabled byte is +0x375. `733780` toggles and emits a command
  on mouse-up. `7337F0` refuses checked-state changes while disabled; the SDK
  deliberately follows that native behavior. `733860` applies 255/128 alpha.
- `CIFEdit` text setter virtual 45 at `70ADB0` updates the IME/input path, not
  just the visible string. Builder code retains this native virtual call.

## Frame and texture rules

`CIFMainFrame::OnCreate` (`90DD80`) creates title ID 0 at (10,12,w-21,12),
drag-area ID 1 at (10,0,w-21,34), and close ID 2 at (w-26,10,16,16).
The builder narrows caption dragging to exclude the close hit area. Its body
fill at (8,34,w-16,h-42) is builder policy shared with the ImGui layer.

`CIFFrame` texture virtual (`90BF70`) derives eight pieces from a prefix:
`left_up`, `mid_up`, `right_up`, `left_side`, `right_side`, `left_down`,
`mid_down`, `right_down`, followed by `.ddj`. `911420` lays out native-sized
corners. `CIFNormalTile` (`912220`) supplies repeated fill from one DDJ;
CIFFrame alone does not provide fill.

`CIFButton` CTextBoard texture setter (`733320`) derives separate `_press`,
`_focus` and `_disable` DDJs from the base filename; it does not infer an atlas
from image dimensions. State texture setters are `733010`, `7321A0`, `7330C0`.
The disabled path checks resource availability before loading. Our ImGui layer
falls back to the complete base image when a variant is missing. It never
cuts a rectangular frame, tab or button into guessed state strips.

Shared resource names and frame metrics live in `sdk/ui/cif_resources.hpp`.
They use the existing game archive loader; no loose skin assets are introduced.

## ImGui imitation and limits

The extension panel uses the native mframe artwork, tiled background, caption
position, close geometry and caption-only dragging. Buttons use separate state
textures; menu_builder checkboxes, buttons and text edits use the game skin.
Remaining standard ImGui tables, sliders, combos and tab bars receive a square
charcoal/brass theme. ImGui still owns focus, clipping, disabled interaction,
text editing and input capture; none of those are routed through game objects.

The deployed Media.pk2 `resinfo/ifcheckbox.txt` identifies the checked child as
`interface\ifcommon\com_checkbutton_on.ddj`. Both on/off textures are verified
16x16 images. ImGui layers these same archive images at integer pixel positions;
there is no extra hover border or approximate vector tick when artwork is present.

Tahoma glyphs use GDI's final-size hinted grayscale rasterization and integer
bearings/advances. Their coverage is copied directly into custom ImGui atlas
rectangles once during initialization, with font scale 1. The previous 30px bake
and half-size rendering are removed. The fallback is an unscaled Tahoma atlas.
This still does not replace all native sound, animation, IME or localization
behavior. Regression checks compare atlas pixels directly with GDI output.
Build/static checks verify ABI boundaries, commands, separate state resource
names, caption/close metrics, resize margins and drag exclusion. Test on the game
PC: both native and ImGui panel close/drag/resize, typing, hidden labels/IDs,
checkbox state, disabled buttons, overlapping-window clicks, nested inspectors,
logout/login and device reset. Visual fidelity and frame time require runtime
verification. Run `build.ps1 -Configuration Release -Check` to build/check/copy
into the main-PC and local debug deployment directories.
