// Test that multiplying two large unsigned values produces a
// correct 128-bit result via to_bits(128, product).

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() -> unit = {
  let a : bits(64) = 0x0000000080000000;
  let b : bits(64) = 0x00000003a098ac30;
  let product : int = unsigned(a) * unsigned(b);
  let result : bits(128) = to_bits(128, product);

  // High 64 bits should be 1
  let hi : bits(64) = result[127..64];
  print_int(unsigned(hi));

  // Low 32 bits should be 0
  let lo : bits(64) = result[63..0];
  print_int(unsigned(lo[31..0]));

  // Bits 63..32 of lo = 0xD04C5618
  print_int(unsigned(lo[63..32]))
}

// EXPECT:
// 1
// 0
// 3494663704
