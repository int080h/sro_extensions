# Client architecture and cleanup audit

Reviewed on 2026-10-07 against this checkout. The build inventories all 119
first-party C++ sources and 182 headers. Review focused on startup/shutdown,
hook installation and draining, event ownership, configuration publication,
network capture/import, D3D lifetime, native UI, and plugin inspection workloads.
This is a static review and local regression validation; it does not certify
every native address or every in-game execution path.

## Layout and ownership

| Location | Responsibility |
| --- | --- |
| `20-Program/core` | Extension startup, config, callback ownership and plugin registry |
| `20-Program/core/hooks` | Required interception points and their installation/teardown |
| `20-Program/sdk/game` | Native world, entities, skills and localization views |
| `20-Program/sdk/process` | Native `CProcess` / `CPS*` state wrappers |
| `20-Program/sdk/ui` | Native `CGWnd` / `CIF*` controls, resources and builder adapter |
| `20-Program/sdk/render` | Native graphics interfaces and archive texture loading |
| `20-Program/sdk/net` | Native messages, streams, sessions and packet construction |
| `20-Program/sdk/runtime` | Native RTTI, class descriptors and bounded inspection |
| `20-Program/sdk/types` | Shared value types and their supporting operations |
| `20-Program/plugins/<feature>` | Feature state, callbacks, menus and snapshots |
| `20-Program/render` | Extension rendering, ImGui skin/font/input and texture cache |
| `20-Program/utils` | Common memory, ABI, COM, hook and diagnostics infrastructure |
| `../tools` | Build/deployment validation and preserved crash-analysis scripts |
| `../Output` | Generated binaries, logs and temporary inspection artifacts |

SDK views retain the native class spelling (`CControler`, `CICharactor`, `CIF*`,
`CPS*`) and expose confirmed layouts/calls. Extension utilities remain named for
their responsibilities. These are subsystem boundaries for this SDK, not a claim
to reconstruct the game's unavailable original source tree.

## Changes

- Clean up the exception handler, diagnostics file and logger on hook-library
  initialization failure. Failed core hook installation now enters cleanup
  instead of continuing with a partial core and installing rendering later.
- Keep native UI/plugin ticks independent of ImGui initialization.
- Move native archive loader ABI handling into `sdk/render/archive_texture`;
  move lookup normalization/caching out of item drawing into `render/texture_cache`.
  Invalidate positive and negative cache entries before reset, on device creation,
  and during rendering teardown. Textures remain borrowed from the engine.
- Replace the splash plugin's private COM wrapper with `utils/com_ptr`. Fix its
  broken move assignment/address overload, provide explicit output replacement,
  and test exactly-once reference release. Release extension-loaded D3DX libraries
  after use at shutdown and release failed candidates immediately.
- Check surface description errors and use signed bitmap row offsets.
- Read immutable config snapshots in the five promotional UI detours.
- Reject malformed packet sessions before large allocations. Imports commit only
  complete results, leaving the existing log intact on failure. Version 1 retains
  its binary layout. Limits are 64 MiB per session, 65,536 packets, and 65,535 bytes
  per capture-point string. Save validates limits before opening the destination
  and checks buffered write/close errors.
- Remove the unused generic VMT hook implementation and obsolete hook macro.
  The bounded, RTTI-preserving native UI instance adapter remains in use.
- Reject invalid alignment arguments in pointer helpers; recognize readable
  copy-on-write pages and require committed memory for executable pointers.
- Move the five fixed-snapshot crash scripts from runtime sources to
  `../tools/crash_analysis/2026-10-02`, retaining their contents.
- Enforce matching disk/Visual Studio folders and declared filter groups.
  Stage/hash-check deployment before replacement, preserve the previous DLL on
  replacement failure, and fail the build when a deployment target is unavailable.
  `build.ps1 -Check` also runs isolated build-tool regression fixtures.

## Validation and remaining runtime work

Run `build.ps1 -Configuration Release -Check` with normal deployment enabled.
The suite now has 25 native check groups plus PowerShell inventory/deployment
checks, including malformed imports and locked-file preservation. Both deployed
DLLs must match the Release DLL's SHA256.

On the game PC, verify login/character selection, native and ImGui windows,
inventory/skill inspectors, packet capture/import, promotional visibility,
logout/login, device reset/window-mode changes, and F7 unload while windows are
open. Measure frame time there; no frame-time improvement is claimed from local
compilation. A reported character-select crash still needs its actual dump and
stack before attributing a cause or declaring it fixed.

Native wrappers target the current v234 executable and use fixed addresses.
Pointer plausibility checks are not lifetime guarantees. The shutdown barrier
deliberately leaves the DLL resident when it cannot prove callbacks/code are idle.
The logger still flushes synchronously for diagnostics reliability; changing that
policy needs measurement and crash-log retention requirements. UI assets remain
in the client archive, with no added loose runtime resources or global UI hooks.
