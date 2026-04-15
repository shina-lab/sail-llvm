// Wide bitvector slice assignment must preserve bits above 64/128.
// This catches truncation in the mask-building path used by constant
// slice writes on wide SIMD-like values.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  var v : bits(512) = 0x0;
  v[127..0] = 0x00112233445566778899aabbccddeeff;
  v[255..128] = 0x112233445566778899aabbccddeeff00;
  print_bits(v[63..0]);
  print_bits(v[127..64]);
  print_bits(v[191..128]);
  print_bits(v[255..192]);
  print_bits(v[511..448])
}

// EXPECT:
// 0x8899AABBCCDDEEFF
// 0x0011223344556677
// 0x99AABBCCDDEEFF00
// 0x1122334455667788
// 0x0000000000000000
