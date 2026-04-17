// `update_subrange_bits(v, hi, lo, slice)` — prelude name for
// `vector_update_subrange`. Both take (base, hi, lo, value) and
// splice `value` into `base` at bits [hi..lo].

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(16) = 0xABCD;
  print_bits(vector_update_subrange(x, 7, 0, 0xFF : bits(8)));   // 0xABFF
  print_bits(update_subrange_bits(x, 15, 8, 0x11 : bits(8)))     // 0x11CD
}

// EXPECT:
// 0xABFF
// 0x11CD
