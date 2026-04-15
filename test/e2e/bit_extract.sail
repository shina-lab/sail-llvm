// Tests that bit extraction from a 32-bit value works correctly.
// This catches bugs in the Sail bit indexing where hi[22] of
// 0x00CF9B00 should return 1 (the D bit in an x86 GDT descriptor).

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let hi : bits(32) = 0x00CF9B00;
  let bit22 : bit = hi[22];
  let bit23 : bit = hi[23];
  let bit21 : bit = hi[21];
  let bit15 : bit = hi[15];
  let bit12 : bit = hi[12];

  print_int(unsigned(bit22));  // D bit = 1
  print_int(unsigned(bit23));  // G bit = 1
  print_int(unsigned(bit21));  // L bit = 0
  print_int(unsigned(bit15));  // P bit = 1
  print_int(unsigned(bit12))   // S bit = 1
}

// EXPECT:
// 1
// 1
// 0
// 1
// 1
