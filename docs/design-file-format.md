# fcsim design file format (.fcd), version 1

This is the whole specification. A reader needs nothing else. A file holds one design: the level's blocks, the player's blocks, the two areas and the level id, exactly, so that loading a file and saving it again gives the same bytes.

## Layout rules

These say exactly what size everything has in the file. Wherever a rule says the file is INVALID, no reader may accept it: there is no partial result.

```
// Fields are stored one after another, in the order they are written. No padding, no
// alignment, no separators, no tags except those written out as fields.
// u8 = 1 byte. u16 = 2 bytes. u32 = 4 bytes. i32 = 4 bytes. f64 = 8 bytes.
// All numbers are little-endian. An f64 is the raw 8 bytes of a finite IEEE-754 double.
// T[n]        exactly n values of T in a row. The count is not stored (n is part of the spec).
// vec<T>      count: u32 (4 bytes), then that many values of T.
//             The count must fit in the rest of the file, otherwise the file is INVALID.
// maybe<T>    present: u8 (1 byte, must be 0 or 1), then one T only if present is 1.
//             The size is 1 byte when absent, and 1 byte plus the size of T when present.
// ref(table)  index: u32 (4 bytes): a position in the named table of this file, from 0.
//             It must be less than the table's length, otherwise the file is INVALID.
// match F { 0 => X, 1 => Y }
//             has no size of its own. The earlier field F (always a u8 here) already chose
//             the variant, so the file holds the chosen struct (X or Y) and nothing else.
//             The size is the size of the chosen struct only, not the larger of the two.
//             A value of F that is not listed makes the file INVALID.
// 'ABCD'      four ASCII letters, stored as those four bytes in that order (41 42 43 44).
//             It is a 4-byte tag, not a number, so there is no byte-order question.
// check, derived, "= value" and a struct's (parameter): have no size. A `check` is a rule
//             the file must obey, otherwise the file is INVALID. A `derived` is a value
//             worked out from the data. Nothing for them is in the file.
```

A file is INVALID if it breaks any `check`, runs out of bytes, or has bytes left over after `crc32`.

Values are deliberately not range-checked: a radius may be zero or negative, a rod may have the same joint at both ends, and coordinates may be huge. The file must be able to hold any design that can be loaded from XML or made in the editor, so a reader must not add range checks of its own. The only value rules are the structural `check`s below.

## The format

```
struct file {
  magic: u32 = 'FCDS'                   // 4 bytes 46 43 44 53; any other value makes the file INVALID
  version: u16 = 1                      // any other value makes the file INVALID
  level_id: i32                         // the level this design is for; -1: not for any level
  build_area: area                      // where the player may build
  goal_area: area                       // where the goal blocks must end up
  joints: vec<joint>                    // table 'joint'; order is significant
  level_blocks: vec<level_block>
  design_blocks: vec<design_block>      // the player's blocks, in order
  crc32: u32

  check crc32 == crc32_zlib(all bytes before this field)    // the usual CRC-32 (poly 0xEDB88320, as in zlib)
  check every joint is used by at least one of:
        (a) being owned by a block, or (b) being attached to by a rod or a wheel
        (a joint may be both: owned by one block and attached to by others)
  check no joint appears more than once in the `owns` lists of all the blocks put together
        (so not in two blocks, and not twice in one block)
  derived build_area.expand = 4         // not stored
  derived goal_area.expand = 0
  derived design_blocks[i].id = i + 1   // only used when saving to the server
}

struct area { x: ff64, y: ff64, w: ff64, h: ff64 }     // 32 bytes. x, y: the area's centre

struct joint { x: ff64, y: ff64 }                    // 16 bytes
// A joint is a point where blocks are connected. The order of the table is part of the
// design: two files with the same joints in a different order are different designs.

struct level_block {                    // 1 + 16 + 24 = 41 bytes (rectangle), or 1 + 16 + 8 = 25 (circle)
  kind: u8                              // 0 static rectangle, 1 dynamic rectangle,
                                        // 2 static circle, 3 dynamic circle
  check kind <= 3
  x: ff64, y: ff64                        // centre
  size: match kind { 0 => rect_size, 1 => rect_size, 2 => circle_size, 3 => circle_size }
  derived is_static = (kind == 0 or kind == 2)
  derived is_goal = false
}
// Static blocks never move. Dynamic blocks fall. Level blocks belong to the level, not the
// player's design, and own no joints.
struct rect_size   { w: ff64, h: ff64, angle: ff64 }  // 24 bytes. angle in radians
struct circle_size { radius: ff64 }                 // 8 bytes

struct design_block {                   // 1 + the chosen body (60, 72, 72, or 38 + the maybe)
  kind: u8                              // 0 goal box, 1 solid rod, 2 water rod, 3 wheel
  check kind <= 3
  body: match kind {                    // no bytes of its own: the chosen struct's bytes follow
    0 => goal_box,                      // 60 bytes
    1 => rod(thickness: 8),             // 72 bytes. solid. The (thickness) is not stored
    2 => rod(thickness: 4),             // 72 bytes. water
    3 => wheel                          // 38 bytes + the maybe: 39 or 55 bytes in all
  }
}

struct goal_box {                       // 5 * 8 + 5 * 4 = 60 bytes
  x: ff64, y: ff64, w: ff64, h: ff64        // centre, width, height
  angle: ff64                            // radians
  center: ref(joint)
  corners: ref(joint)[4]                // 16 bytes: four refs in a row
  derived is_goal = true                // a goal box must end up in the goal area
  derived owns = [center, corners[0], corners[1], corners[2], corners[3]]
}

struct rod(thickness) {                 // 8 * 8 + 2 * 4 = 72 bytes
  x: ff64, y: ff64                        // the rod's centre
  length: ff64
  angle: ff64                            // radians
  ends: ff64[4]                          // x0, y0, x1, y1: the endpoints that x, y, length and angle
                                        // were worked out for (32 bytes)
  from: ref(joint)
  to: ref(joint)
  derived is_goal = false
  derived owns = []
  derived attached_to = [from, to]
}
// A rod lies between the joints `from` and `to`; where those joints are is where the rod is.
// x, y, length and angle are the rod's own values, kept so that saving never changes them.
// If `ends` equals the positions of the two joints, the rod's own values are current. If it
// does not, the joints were moved after the values were set, and the values are stale.
// Both cases are stored exactly and neither is an error.

struct wheel {                          // 8 + 8 + 1 + 1 + 4 + 16 = 38 bytes, then the maybe
  radius: ff64
  angle: ff64                            // radians
  spin: u8                              // 0 none, 1 clockwise, 2 counter-clockwise
  is_goal: u8                           // 0 or 1. A goal wheel must end up in the goal area
  center: ref(joint)                    // the wheel's position; may be shared with rods or other wheels
  spokes: ref(joint)[4]                 // joints on the rim, 16 bytes
  inner: maybe<ref(joint)[4]>           // 1 byte if absent, 1 + 16 if present
  check spin <= 2 and is_goal <= 1
  check (inner.present == 1) == (radius > 20)   // compared as doubles
  derived owns = spokes ++ (inner if present)   // not center
  derived attached_to = [center]
}

struct ff64 {
  value: f64

  check is_finite(value) // not infinity, not nan
}
```

## Reading a file into a design

Rods and wheels are attached to the joints named in `attached_to`, in the order the blocks appear in the file, and for a rod `from` before `to`. A block is the owner of a joint if the joint is in its `owns`. A joint nobody owns is free.

## The text dump

Every implementation can print an accepted file as text, so two implementations can be compared with a plain diff. Every f64 is written as 16 lowercase hex digits of its 8 bytes read as a little-endian u64 (so 1.0 is `3ff0000000000000`). Every other number is written in decimal. The lines are, in this order, each ending with a single `\n`, with single spaces between items:

```
fcd 1
level_id <i32>
build_area <x> <y> <w> <h>
goal_area <x> <y> <w> <h>
joints <count>
joint <index> <x> <y>                         (one per joint)
level_blocks <count>
level_block <index> <kind> <x> <y> <w> <h> <angle>     (kind 0 or 1)
level_block <index> <kind> <x> <y> <radius>            (kind 2 or 3)
design_blocks <count>
goal_box <index> <x> <y> <w> <h> <angle> <center> <c0> <c1> <c2> <c3>
rod <index> <thickness> <x> <y> <length> <angle> <e0> <e1> <e2> <e3> <from> <to>
wheel <index> <radius> <angle> <spin> <is_goal> <center> <s0> <s1> <s2> <s3> <inner>
```

Every `<index>` counts from 0 within its own list: joints, level blocks, and design blocks (all three kinds of design block share one count). A `<center>`, `<from>` and similar joint reference is the joint's index. `thickness` is 8 or 4. For a wheel, `<inner>` is `-` when absent, or four joint indexes `i0 i1 i2 i3`.

## Invalid files

A file is INVALID if it breaks any rule above, and a reader must not accept it. This includes a wrong magic or version, a bad CRC, too few or too many bytes, a count that does not fit in the file, a ref past the end of its table, a kind or flag value not listed, a non-finite number, a joint used by nothing, a joint owned twice (by two blocks, or twice by one), and a wheel whose `inner` does not match its radius.
