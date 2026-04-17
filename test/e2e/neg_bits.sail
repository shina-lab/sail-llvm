// `neg` on a bitvector: two's-complement negation. sema lists
// `neg` as a known builtin.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // neg of a bitvector should be the two's complement (0 - x).
  print_bits(neg(0x01 : bits(8)));   // 0xFF
  print_bits(neg(0x80 : bits(8)));   // 0x80 (-128 = 0x80 in 8-bit)
  print_bits(neg(0x00 : bits(8)));   // 0x00
  print_bits(neg(0x7F : bits(8)))    // 0x81
}

// EXPECT:
// 0xFF
// 0x80
// 0x00
// 0x81
