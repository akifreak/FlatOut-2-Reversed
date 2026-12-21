## Helpers of the narrowphase

The narrowphase (`0x005692B0`) calls three small routines that [collide.c](physics/collide.c)
rebuilds. The narrowphase itself stays lifted.

### What a body hands on (`0x0056A6B0`)

`fo2_body_inherit_impact_source` runs when one body hits another. A body keeps the body that hit
it last at `+0x12C`. The hit body takes over the other's `+0x12C`, and so does every body of its
group (header at `+0xB0`, chain at `+0xB4`). A body with bit `0x800` of `+0xB8` set and a nonzero
word at `+0x128` has an impact it has not reported. The routine clears the bit and calls the
function pointer at `+0x15C` of the new source with the body and the word at `+0x144` of the
source. A body without a source still loses the bit and tells nobody. The purpose of the fields
is read from their use here and in the queue of `0x00565EA0`: `+0x15C` is a callback like `+0x150`
and the source seems to be another rigid body (the car that did the hitting).

### The pool of contact joints (`0x0056A850`)

`fo2_add_contact_joint` takes the next of 0x400 records of 0x44 bytes from `+0xF720` of the
world and bumps the count at `+0x20720`. It does nothing when the pool is full. The record is
initialised through the method at `+8` of the table in its first word (the one indirect call),
and joins the joint list of each body: a node of four words (unused, other body, next, previous)
at `+0x24` for the first body and at `+0x14` for the second, the list head at `+0xFC` of the
body. The arguments are the world, the first body and the geometry on the stack (`ret 0x10`, the
flags last) and the second body in `edi`. Without a second body the contact is with the track.

The record then gets its contact parameters. For the track the friction (`+0x3C`) is the table
entry of the geometry's surface (the word at `+0x34`, five words per entry at the pointer at
`+0xF71C` of the world) times the friction of the body (`+0x118`), and `+0x40` is another word
of the entry, scaled by 1.25 when bit 3 of the flags is set. For two bodies the routine
compares their classes, bits `0x200000` and `0x800000` of `+0xB8`:
- the same class: the friction is the mean of the two, `+0x40` is 0.7;
- both soft (`0x200000`): `+0x10` is the world's value at `+0x910`, and bit `0x10` or `0x20`
  of the record's flags says which body has `0x800000`; friction 0.75;
- only one soft body: when the other body has `+0x13C` zero and the product of the soft one's
  `+0x10C` and the other's `+0xDC` is below 50, the soft one's `+0x168` goes to `+0x10` and
  bit `0x10` (first body) or `0x20` (second body) is set; otherwise `+0x10` is 1.0. Friction 0.75.

### What is odd

The test of the product against 50 uses the x87 compare and `jp`, so only an ordered less-than
passes; a NaN keeps the default. In the `0x800000` case the first body is tested for `0x200000`
and the second one is assumed to be the soft one without a check.

### Growing the vector of records (`0x0056AA50`)

The vector (begin, end, end of room) holds 36-byte contact records. It divides the used bytes by
36 with a multiplication by `0x38E38E39` and asks the reservation (`0x00566220`) for one and a
half times that count, or two when there are none or one. The caller calls it when the end equals the
end of the room and then appends a record.
