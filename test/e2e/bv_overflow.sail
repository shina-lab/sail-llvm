// Bitvector arithmetic wraps modulo 2^N. Previously bits(8) * 2 was
// computed in 64-bit and printed as 0x1FE; now the result type
// follows the LHS bitvector width and the int operand gets coerced
// down, so we get the correct 0xFE.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let a : bits(8)  = 0xff;
  let b : bits(16) = 0xffff;
  print_bits(a + (0x1 : bits(8)));   // 0x00
  print_bits(a * 2);                  // 0xFE
  print_bits(b + (0x1 : bits(16)));  // 0x0000
  print_bits(b * 2);                  // 0xFFFE
  // bits(N) op bits(N) — pick the wider width if they differ.
  let c : bits(32) = 0x12345678;
  print_bits(c + (0x10000000 : bits(32)));   // 0x22345678
  print_bits(c << 4)                          // 0x23456780
}

// EXPECT:
// 0x00
// 0xFE
// 0x0000
// 0xFFFE
// 0x22345678
// 0x23456780
