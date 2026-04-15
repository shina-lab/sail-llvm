// Test that unsigned multiplication of two N-bit values preserves
// the high N bits of the 2N-bit result, using polymorphic width
// with bounded-set specialization (mirrors x86 MUL pattern).
//
// For N=64: RAX=0x80000000, src=0x3a098b7e8
// Product = 0x1_D04C5BF4_00000000 (97 bits, upper 64 bits = 1)

default Order dec

$include <prelude.sail>
register R_LO : bits(64)
register R_HI : bits(64)

val exec_mul : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), bits('os), bits('os)) -> unit
function exec_mul(os, a, b) = {
  let product : int = unsigned(a) * unsigned(b);
  let result : bits('os * 2) = to_bits_truncate(product);
  R_LO = zero_extend(result[(os - 1)..0]);
  R_HI = zero_extend(result[(os * 2 - 1)..os]);
}

val main : unit -> unit

function main() -> unit = {
  exec_mul(0x0000000080000000, 0x00000003a098b7e8);

  // Low 64 bits
  print_bits(R_LO);
  // High 64 bits (must be 1, not 0)
  print_bits(R_HI);
}

// EXPECT:
// 0xD04C5BF400000000
// 0x0000000000000001
