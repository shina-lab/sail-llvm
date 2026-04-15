// Tests that extern functions returning bits('n) where n > 64
// correctly return all bits without truncation.
//
// This is a regression test for a bug where the SIR defaulted
// polymorphic bitvector returns to FBits(64), truncating wider
// values like the 80-bit LGDT descriptor reads.

default Order dec

$include <prelude.sail>
// Extern that returns bits(80). The C implementation should
// return a value where bits 64-79 are 0xABCD.
val test_read80 : int -> bits(80)

val main : unit -> unit

function main() = {
  // Call the extern with a known value
  let result : bits(80) = test_read80(0x1234567890ABCDEF);

  // Extract and check the low 64 bits
  let lo : bits(64) = result[63..0];
  print_int(unsigned(lo));

  // Extract and check the high 16 bits
  // If truncation occurred, this would be 0 instead of 0xABCD
  let hi : bits(16) = result[79..64];
  print_int(unsigned(hi))
}

// EXPECT:
// 1311768467294899695
// 43981
