# Notes for the move into src/README.md (package C, wp/world)

## The queue of bodies

The world keeps a vector of body pointers at `+0x8D0` (begin, end, end of the allocation). A body with something at
`+0x150` waits there with the state bit `0x1000` until the world runs the queue. `0x00565EA0` runs it: it reads the end once, and
for every body calls the function stored at `+0x150` of the body with two arguments, the time step of the world (`+0x20724`) and the word at
`+0x144` of the body. The callee leaves the cleaning of the arguments to the caller. After the call the body loses the bit `0x1000`;
when all have run, the end of the queue moves back to the beginning. `0x00565CB0` takes a body out of the world: only a body
in the sweep (bit `0x200`) does anything. It releases the body (`0x00565DC0`), removes the body's box at `+0x40` from the sweep
(`0x0056E7F0`) and clears the bit `0x200`. A queued body also loses the bit `0x1000` and its slot: the queue is searched linearly,
the slots behind the one found move forward by the CRT's memmove (`0x005FFC40`) and the end moves back by one slot. A body that the search does not find still
moves the end back by one slot, and the last slot then is lost. `0x00566220` is the vector's growth for records of 36 bytes (nine words): when the capacity in bytes
is smaller than count × 36, the block is reallocated by `0x006035E0` (old block, new size), and begin, end and the end of the allocation are set for the used part and the new size.
The routine is used by the constructor of the world for a vector at `+0x20754`, with a count of 0x18.

## Constructing and destroying the world

`0x00565A10` constructs the world (the sweep's grid, then the rest): after the sweep's initialisation (`0x0056E180`) it takes four blocks of
`0x1000` bytes from the allocator `0x006035E0` (old block 0, size `0x1000`) in this order: the queue of bodies (`+0x8D0`), and, after
the empty circular list of bodies at `+0x8DC`, three vectors at `+0x8EC`, `+0x8F8` and `+0x904` (the last holds the contacts; the first two are
not understood yet). Each vector is three words: begin, end (both the block) and the end of the allocation. `0x400` objects of `0x44` bytes from `+0xF720` get the
word `0x0067BC0C`, which looks like a vtable. The vector of records at `+0x20754` is emptied and gets room for `0x18` records (`0x00566220`). The rest
are constants: `1.0f` at `+0x910`, the floats `0x3727C5AC` (`+0x20738`), `0x3DCCCCCD` (`+0x2073C`), `0.25f` (`+0x20740`), `1.25f` (`+0x20744`) and zeros.
`0x00565B90` destroys it: the block of the records is freed (its address is copied to `+0x20758` first), the `0x400` objects get the word
`0x0066A064` of the base class (counting down from `+0x20720`), the blocks of `+0x904`, `+0x8F8`, `+0x8EC` are freed, the circular list is cleared (`0x005661F0`),
the queue's block is freed and the sweep's pool at `+0x858` is released (`0x0054D440`, which frees a chain of blocks and keeps its last one).
The free is the CRT's `0x006023ED`.

The harness's allocator stub hands out one fixed block, so all four vectors of the construction get the same block: the comparison with the lift
proves registers, stack and memory but cannot tell which block went to which vector. The unit test in `test_world.c` has an allocator that counts and checks the assignment.
`0x006023ED` is a stub in `compare.c` that folds the freed pointers into the word `0x121380`.

## Table rows

| Address | Function | Readable version |
| `0x00566220` | make room for a number of 36-byte records in a vector | `fo2_vector_reserve_records` |
| `0x00565EA0` | run the callbacks of the queued bodies and empty the queue | `fo2_world_run_queue` |
| `0x00565CB0` | take a body out of the sweep and the queue | `fo2_world_remove_body` |
| `0x00565A10` | construct the world | `fo2_world_create` |
| `0x00565B90` | destroy the world | `fo2_world_destroy` |

The harness gets stubs for `0x005FFC40` (memmove, its jump tables are in the code section that the harness does not load), the callback address `0x00A00020` in `compare_triangles.inc`
(`recomp_lookup_manual`) and the adapter test `tests/adapters/link.c` gets aborting stubs for `0x006035E0`, `0x005FFC40`, `0x006023ED` and `0x0054D440`.
