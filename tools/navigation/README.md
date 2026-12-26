# Navigation research catalogue

Start with [native-world-systems.md](../../sro_ext_client/docs/native-world-systems.md)
for native function flows, data layouts, packet handlers and coverage limits.
`ida-evidence-2026-10-16.json` preserves the audit's decompiler snapshots for the
fingerprinted executable. Null entries identify failed decompilations; inferred
types and calling conventions are not callable SDK declarations.
`registration-evidence-2026-10-16.json` separately preserves packet registrations,
resource loader dispatch and optional/NPC interaction loader excerpts.

`export_textdata.py` reads extracted textdata offline and produces
`textdata-catalog.json`. It does not modify assets or provide runtime game files.

```powershell
python tools/navigation/export_textdata.py tools/Client_Rigid/Media/server_dep/silkroad/textdata --output tools/navigation/textdata-catalog.json
python tools/navigation/test_export_textdata.py
python tools/navmesh/test_inspect_nvm.py
```

If Python is not on PATH, use the bundled Python executable returned by Codex's
workspace dependencies tool.

The catalogue retains source SHA256, row/column counts, active gates and directed
links, NPC spawn matches, unknown conditions and extra fields, raw map definitions,
optional-teleport rows and authored-route summaries. Worldmap-localinfo rows are
inventoried rather than copied in full. It does not infer server eligibility,
prices, live NPC availability, arbitrary dungeon coordinates or walkable paths.

Current source inventory: 322 active gates, 360 links, 212 outdoor gates,
18,517 NPC spawn rows, 72 authored points in five paths. Twelve custom link rows
contain an extra trailing field after the native category column; each is reported
without changing the schema. An absent gate NPC spawn is not proof of an invalid
gate: building/portal definitions and live objects are separate sources.

Use the older [NVM inspector](../navmesh/README.md) for geometry. Textdata map
images and tutorial point lists are not a replacement for mesh connectivity.

Validation on 2026-10-16: six catalogue regression checks and five NVM inspector
checks passed. Regenerating the catalogue matched the saved JSON exactly; all six
links from the main research reference resolved. Evidence JSON contains 78 function
entries, including two explicitly failed decompilations, without truncated code.
This research/tool pass did not change the runtime DLL or game data.

## Smoothness experiment

`planner_study.cpp` uses the real planner header with synthetic rectangle
obstacles. Build the standalone `planner_study.vcxproj` with MSBuild Release/Win32,
then run `Output/NavigationStudy/planner_study.exe`. Saved results are in
`planner-study-results.json`; see the [study](../../sro_ext_client/docs/navigation-smoothness-study.md)
for assumptions, the supplied journey analysis and implementation priorities.
The 100ms-per-node totals describe scheduling, not measured game travel times.

After the implementation, run the study executable with `--sliced` to exercise
the real query-budget API. The saved comparison is
`planner-study-improved-results.json`; its query slices are multiplied by the
16ms minimum cadence, with zero simulated native latency. The real two-millisecond
yield can reduce queries per slice. Keep the older results as the baseline.

`planner-study-optimized-results.json` records the subsequent indexed-open-set
optimization. All preceding fields match the improved-planner snapshot exactly
on eight scenarios; `open_comparisons` is the additional operation counter.
This comparison tests the pure planner; native negative-query caching and command
endpoint reuse require runtime checks in the game.
