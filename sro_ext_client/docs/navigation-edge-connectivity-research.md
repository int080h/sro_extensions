# Runtime terrain edge connectivity

Read-only IDA investigation, 2026-10-29, using the existing
`debug/sro_client.exe.i64` database (32-bit, image base 0x400000). The database
reports its original input as a different path; its executable fingerprint was
not established during this pass. Addresses require matching-build verification.

`CF2D00` attaches a terrain internal edge to its region's quad cells. It indexes
the region's cell vector at region +0x4C, with 0x78-byte cells, using the u16
values at edge +0x34 and +0x36. The resulting cell pointers go to edge +0x08 and
+0x0C. For the first cell, edge +0x31 selects one of the 0x10-byte containers
beginning at cell +0x38. `CF2C70` appends the edge pointer to that container,
and cell +0x1C is incremented. The second cell is attached similarly using
edge +0x32 only when `(edge[0x30] & 3) == 0`.

`CF2DE0` handles a global terrain edge. It asserts that the owning region's
ID matches edge +0x38, attaches the first cell through edge +0x34 and side
+0x31, and initializes the second cell pointer to null. When the low two bits
of edge +0x30 are zero, it looks up region edge +0x3A through region-manager
vtable +0x80 and resolves the other cell by edge +0x36 if that region is loaded.
Thus an absent second cell can mean an unloaded neighboring region; it must
not automatically be treated as an impassable boundary.

The file reader `CBD5F0` reads the 16-byte geometry followed by three bytes and
two 16-bit associations. Runtime fields above occur in a containing edge object;
the reader's offsets are relative to its data subobject and should not be cast
directly from file bytes. These observations establish cell adjacency wiring,
not whether every attached edge is traversable, the geometry endpoint ordering,
or object and dungeon connectivity. A global route graph must resolve those
contracts and distinguish unloaded geometry from an actual obstruction before
using these edges for movement. No runtime bindings or route behavior were
changed by this investigation.
