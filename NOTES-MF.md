# MF: the strict comparison's failure in `fo2_mesh_query`

**The query was right; the fixture was not.** NP_STRICT's first failure (`one pair`, case 251) came from one
triangle (tag 0x1c) whose vertex 1 lay in the narrowphase's dead stack (0x564000-0x57F000): the wide
triangle formats index vertices up to 3 MB past the table (19-bit index times 6), and `NP_VERTICES` was
`MCOL_VERTICES` = 0x4A0000, so a random packed byte pattern reached the stack. There the lift's frame
(0x1fd4 bytes at the entry) and the readable query's frame (below it) hold different words, the vertex read
differently (z -0.716 against 0.5625), the triangle missed in one run. Traced with per-triangle prints of the
vertices and the pointers (0x57c88c, 0x585ab8) on both sides; everything else of that query was identical.
Not a bug for the game: real meshes index inside their table.

Changes:
- `compare_narrow.inc`: the vertex table at `NP_VERTICES = 0x602000` (above the narrowphase's stack and heap) and the packed bytes of its meshes with the top bit clear (reach under 2 MB, the guest memory ends at 0x904000; the wide formats alone reach 4 MB). NP_STRICT is clean.
- `compare_meshcol.inc`: two new kinds of mesh in two cases of every eight (n%8 == 5, 6): full trees of
  32 to 256 leaves (up to 256 triangles unpacked of the up to ~4000 in reach) and chains of 38 to 46 levels
  (one pending subtree per level, the original's room), both with the vertices at 0.25/16384 per unit and the box
  within 0.3 of the origin, so contacts pile up. The self-check demands at least 200 cases with more than three raw
  contacts and 20 that hit the loop's stop at 32 (2745 and 2287 now); the raw count is read from the contact
  pointer the query leaves in its argument slot.

Not mirrored, on purpose: the lift has no guard for the pending subtrees (room for 46, then it writes into the leaf
pairs), none for the leaves (256, then it writes into the triangle records), and none for the vertex reach. The readable
query's guards (`FO2_MESH_QUERY_STACK`, `_LEAVES`) only keep it memory-safe past what a real mesh reaches; the chain
with 47 or more levels differs by design (case 6 showed it), so the comparison stays at 46 and the 256 leaves.
