// Bitvector slice assignment: v[hi..lo] = rhs.
// Two related fixes landed together:
//  1. `var v : bits(N) = ...` previously dropped the type annotation
//     and lowered the slot as i64, so a bits(32) became a 64-bit
//     value and the slice arithmetic ran in the wrong width.
//  2. Index-LHS for FBits was unhandled in Assign — only the vector
//     case was wired up, so v[hi..lo] = ... was silently dropped.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  var v : bits(32) = 0x00000000;
  v[7..0]   = 0xab;
  v[15..8]  = 0xcd;
  v[31..16] = 0xdead;
  print_bits(v);

  // Read-modify-write of a single byte slice on a register.
  var w : bits(16) = 0xffff;
  w[7..0] = 0x00;
  print_bits(w);
  w[15..8] = 0x12;
  print_bits(w)
}

// EXPECT:
// 0xDEADCDAB
// 0xFF00
// 0x1200
