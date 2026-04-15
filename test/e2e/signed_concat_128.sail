// Test that comparing a negative int with a wide int (from pow2)
// preserves sign. Sail's int is arbitrary-precision, so comparing
// a negative quotient against pow2(63)-1 must work correctly.
//
// Bug: when widening i64 to i128 for comparison, coerce_to used
// zext instead of sext, turning -555500 into a huge positive number.

default Order dec

$include <prelude.sail>
register R : bits(64)

val main : unit -> unit

function main() -> unit = {
  let neg : int = 0 - 555500;

  // pow2(63) - 1 = INT64_MAX = 9223372036854775807
  // neg = -555500
  // (pow2(63) - 1) < neg should be false
  if (pow2(63) - 1) < neg then {
    print_endline("overflow")
  } else {
    print_endline("fits")
  };

  // Also check the lower bound: neg < -pow2(63) should be false
  if neg < negate(pow2(63)) then {
    print_endline("underflow")
  } else {
    print_endline("ok")
  }
}

// EXPECT:
// fits
// ok
