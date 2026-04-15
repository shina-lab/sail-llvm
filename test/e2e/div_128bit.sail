// Test unsigned division of a 128-bit concatenated value.
// Mirrors x86 DIV: unsigned(RDX @ RAX) / unsigned(src)
// RDX=0, RAX=0xff11000001dfffff, src=0x200000

default Order dec

$include <prelude.sail>
register R : bits(64)

val main : unit -> unit

function main() -> unit = {
  let rdx : bits(64) = 0x0000000000000000;
  let rax : bits(64) = 0xff11000001dfffff;
  let src : bits(64) = 0x0000000000200000;

  let dividend : int = unsigned(rdx @ rax);
  let divisor : int = unsigned(src);
  let quotient : int = dividend / divisor;
  let remainder : int = dividend - quotient * divisor;

  // quotient = 0x7f88800000e
  R = to_bits_truncate(64, quotient);
  print_bits(R);

  // remainder = 0x1fffff
  R = to_bits_truncate(64, remainder);
  print_bits(R);
}

// EXPECT:
// 0x000007F88800000E
// 0x00000000001FFFFF
