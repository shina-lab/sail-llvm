// Bitvector shift builtins exposed by the Sail prelude:
// `sail_shiftleft`, `sail_shiftright`, `sail_arith_shiftright`.
// All take (bitvector, int) and return a bitvector of the same
// width. Sema lists these as known builtins but nothing was
// lowering them.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(8) = 0x12;
  print_bits(sail_shiftleft(x, 4));         // 0x20
  print_bits(sail_shiftright(x, 2));        // 0x04
  // arith_shiftright sign-extends — 0x80 >> 4 fills with 1s.
  let y : bits(8) = 0x80;
  print_bits(sail_arith_shiftright(y, 4))   // 0xF8
}

// EXPECT:
// 0x20
// 0x04
// 0xF8
