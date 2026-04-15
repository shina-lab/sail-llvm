// Sail int is arbitrary-precision signed. Comparing a negative int
// with a wide int (from pow2) must preserve the sign.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() -> unit = {
  let big : int = pow2(63);   // 2^63, needs i128
  let neg : int = 0 - 1;     // -1, fits in i64

  // -1 < 2^63 is obviously true
  if neg < big then {
    print_endline("correct")
  } else {
    print_endline("wrong")
  }
}

// EXPECT:
// correct
