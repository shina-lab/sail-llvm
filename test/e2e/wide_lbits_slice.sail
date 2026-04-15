// Tests that the runtime slice() function works for wide (>64-bit) lbits.
// The C extern receives a wide bitvector, slices it using the runtime
// slice() API, and returns the sliced portion.

default Order dec

$include <prelude.sail>
// Extern: slice bits [hi..lo] from a wide bitvector
val extern_slice : forall 'n 'm, 'n > 0 & 'm > 0. (bits('n), int('n), int, int('m)) -> bits('m)

val main : unit -> unit

function main() = {
  // Build an 80-bit value: 0xABCD_0123456789ABCDEF
  let hi : bits(16) = 0xABCD;
  let lo : bits(64) = 0x0123456789ABCDEF;
  let v80 : bits(80) = hi @ lo;

  // Slice low 32 bits [31..0]
  let r1 : bits(32) = extern_slice(v80, 80, 0, 32);
  print_int(unsigned(r1));  // 0x89ABCDEF = 2309737967

  // Slice bits [63..32]
  let r2 : bits(32) = extern_slice(v80, 80, 32, 32);
  print_int(unsigned(r2));  // 0x01234567 = 19088743

  // Slice high 16 bits [79..64]
  let r3 : bits(16) = extern_slice(v80, 80, 64, 16);
  print_int(unsigned(r3));  // 0xABCD = 43981

  // Build a 128-bit value and slice across word boundary
  let v128 : bits(128) = 0xDEADBEEFCAFEBABE0123456789ABCDEF;
  let r4 : bits(64) = extern_slice(v128, 128, 32, 64);
  // bits [95..32] = 0xCAFEBABE01234567
  print_int(unsigned(r4[31..0]))  // 0x01234567 = 19088743
}

// EXPECT:
// 2309737967
// 19088743
// 43981
// 19088743
