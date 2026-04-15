// Tests passing a polymorphic bitvector (lbits) as a parameter
// to an extern function and getting a result back.

default Order dec

$include <prelude.sail>
// Extern that takes bits('n) and returns the number of set bits
val count_ones : forall 'n, 'n > 0. (bits('n), int('n)) -> int

val main : unit -> unit

function main() = {
  // 64-bit value with known number of set bits
  let v64 : bits(64) = 0xFF00FF00FF00FF00;
  let c64 = count_ones(v64, 64);
  print_int(c64);  // 32 ones

  // 8-bit value
  let v8 : bits(8) = 0xFF;
  let c8 = count_ones(v8, 8);
  print_int(c8);   // 8 ones

  // 128-bit value built by concatenation
  let hi64 : bits(64) = 0x00000000000000FF;
  let lo64 : bits(64) = 0xFF00000000000000;
  let v128 : bits(128) = hi64 @ lo64;
  let c128 = count_ones(v128, 128);
  print_int(c128)  // 8 + 8 = 16 ones
}

// EXPECT:
// 32
// 8
// 16
