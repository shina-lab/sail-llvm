// Tests round-tripping a polymorphic bitvector through an extern:
// Sail creates a value, passes it to C, C modifies it, returns it,
// Sail checks the result. This exercises both lbits parameter
// passing and lbits return in the same call.

default Order dec

$include <prelude.sail>
// Extern: takes bits('n), flips all bits, returns bits('n)
val flip_bits : forall 'n, 'n > 0. (bits('n), int('n)) -> bits('n)

val main : unit -> unit

function main() = {
  // 64-bit round trip
  let v1 : bits(64) = 0x00000000FFFFFFFF;
  let r1 : bits(64) = flip_bits(v1, 64);
  let lo1 : bits(32) = r1[31..0];
  let hi1 : bits(32) = r1[63..32];
  print_int(unsigned(lo1));  // flipped low 32: 0x00000000
  print_int(unsigned(hi1));  // flipped high 32: 0xFFFFFFFF = 4294967295

  // 80-bit round trip: build value via concatenation
  let hi16 : bits(16) = 0xABCD;
  let lo64_2 : bits(64) = 0x0000000000000000;
  let v2 : bits(80) = hi16 @ lo64_2;
  let r2 : bits(80) = flip_bits(v2, 80);
  let lo2 : bits(64) = r2[63..0];
  let hi2 : bits(16) = r2[79..64];
  // flip of 0x0000000000000000 = 0xFFFFFFFFFFFFFFFF
  print_int(unsigned(lo2[31..0]));  // low 32 of flipped lo = 0xFFFFFFFF = 4294967295
  // flip of 0xABCD = 0x5432
  print_int(unsigned(hi2))          // 0x5432 = 21554
}

// EXPECT:
// 0
// 4294967295
// 4294967295
// 21554
