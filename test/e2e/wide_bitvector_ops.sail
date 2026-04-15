// Tests operations on bitvectors wider than 64 bits.
// Exercises the code paths used by LGDT (80-bit reads),
// XMM operations (128-bit), etc.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // 80-bit concatenation and slicing
  let hi16 : bits(16) = 0xFFFF;
  let lo64 : bits(64) = 0xDEADBEEFCAFE1234;
  let wide : bits(80) = hi16 @ lo64;

  // Extract and verify
  let got_lo : bits(64) = wide[63..0];
  let got_hi : bits(16) = wide[79..64];

  // lo should be 0xDEADBEEFCAFE1234
  print_int(signed(got_lo));
  // hi should be 0xFFFF = 65535
  print_int(unsigned(got_hi));

  // 128-bit operations
  let a : bits(64) = 0x1122334455667788;
  let b : bits(64) = 0xAABBCCDDEEFF0011;
  let c : bits(128) = a @ b;
  let c_lo : bits(64) = c[63..0];
  let c_hi : bits(64) = c[127..64];
  print_int(signed(c_lo));
  print_int(unsigned(c_hi));

  // 80-bit from struct field (simulates LGDT descriptor)
  // The LGDT bug: bits 64-79 of an 80-bit value were lost
  let desc : bits(80) = 0xFFFFFFFF81604000_007F;
  let base : bits(64) = desc[79..16];
  let limit : bits(16) = desc[15..0];
  print_int(unsigned(limit));  // 0x7F = 127
  // base should be 0xFFFFFFFF81604000
  let base_hi : bits(32) = base[63..32];
  print_int(unsigned(base_hi))  // 0xFFFFFFFF = 4294967295
}

// EXPECT:
// -2401053089206496716
// 65535
// -6144092013047381999
// 1234605616436508552
// 127
// 4294967295
