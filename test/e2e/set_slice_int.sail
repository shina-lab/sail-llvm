// set_slice_int(len, val, start, slice): Sail prelude builtin that
// replaces `len` bits of integer `val` starting at bit `start` with
// `slice`. Used by sail-x86's generated IR.
//   set_slice_int : (int('w), int, int, bits('w)) -> int

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Replace low 8 bits of 0xAABB with 0xCC, giving 0xAACC = 43724.
  print_int(set_slice_int(8, 0xAABB, 0, 0xCC : bits(8)));
  // Replace bits 8..15 of 0xAABB with 0xEE, giving 0xEEBB = 61115.
  print_int(set_slice_int(8, 0xAABB, 8, 0xEE : bits(8)));
  // Zero out the low byte, giving 0xAA00 = 43520.
  print_int(set_slice_int(8, 0xAABB, 0, 0x00 : bits(8)))
}

// EXPECT:
// 43724
// 61115
// 43520
