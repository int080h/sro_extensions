# Offline navmesh research tools

`inspect_nvm.py` decodes the verified v234 outdoor NVM section layout into
object placements, cells, and edges. It does not modify the game or assets.
Use `--json path.json` for one file, or a directory and `--report path.json`
to validate a collection. Directory failures identify unsupported or incomplete
data; they do not establish corruption.

```powershell
python tools/navmesh/test_inspect_nvm.py
python tools/navmesh/inspect_nvm.py tools/Client_Rigid/Data/navmesh --report tools/navmesh/validation-report.json
python tools/navmesh/inspect_nvm.py tools/Client_Rigid/Data/navmesh/nv_7fee.nvm --json Output/navmesh-7fee.json
```

The current collection validates 6,044 files exactly; 101 shorter files remain
unsupported. The summary records their paths and failure offsets. Five regression
tests exercise parser bounds and malformed input. Object and dungeon mesh
formats, full passability semantics, and route planning are not implemented.

See [native navigation analysis](../../sro_ext_client/docs/native-navigation-analysis.md)
for the address map, coordinates, mutable query semantics, movement integration,
and remaining questions. `ida-evidence.json` preserves selected native
pseudocode, which must not be used directly as callable ABI declarations.
