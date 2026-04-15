// Immutable let with bits type annotation. Two related fixes:
//  - The let lowering only honoured type annotations on `var`
//    bindings, so `let a : bits(8) = 0xff` lost the width and the
//    binding became i64.
//  - print_bits read the width from the most recent SIR instr,
//    which for a Var lookup of a cached let value was unrelated
//    code; switch to value_ty_for which records the binding's
//    actual type.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let a : bits(8)  = 0xff;
  let b : bits(16) = 0xffff;
  let c : bits(32) = 0xffffffff;
  let d : bits(64) = 0xffffffffffffffff;
  print_bits(a);
  print_bits(b);
  print_bits(c);
  print_bits(d);
  // Same value, different declared widths.
  let e : bits(8)  = 0x42;
  let f : bits(16) = 0x42;
  let g : bits(32) = 0x42;
  print_bits(e);
  print_bits(f);
  print_bits(g)
}

// EXPECT:
// 0xFF
// 0xFFFF
// 0xFFFFFFFF
// 0xFFFFFFFFFFFFFFFF
// 0x42
// 0x0042
// 0x00000042
