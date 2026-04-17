// `bitvector_concat(a, b)` — Sail prelude name for the `@` operator.
// Same semantics as the surface form: append b's bits to a's.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_bits(bitvector_concat(0xAB : bits(8), 0xCD : bits(8)));   // 0xABCD
  print_bits(bitvector_concat(0xF : bits(4), 0x0 : bits(4)));     // 0xF0
  print_bits(bitvector_concat(0b1 : bits(1), 0b0 : bits(1)))      // 0b10
}

// EXPECT:
// 0xABCD
// 0xF0
// 0b10
