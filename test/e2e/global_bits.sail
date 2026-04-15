// Top-level `let X : bits(N) = ...` constants. Sema's let_const_value
// table only stored the int value, so the SIR builder always inlined
// it as i64 and downstream uses lost the bits(N) width.

default Order dec

$include <prelude.sail>
let A : bits(8)  = 0xab
let B : bits(16) = 0xcdef
let C : bits(32) = 0xdeadbeef

val main : unit -> unit

function main() = {
  print_bits(A);
  print_bits(B);
  print_bits(C);
  print_bits(A + (0x1 : bits(8)));
  print_int(unsigned(A));
  print_int(unsigned(B))
}

// EXPECT:
// 0xAB
// 0xCDEF
// 0xDEADBEEF
// 0xAC
// 171
// 52719
