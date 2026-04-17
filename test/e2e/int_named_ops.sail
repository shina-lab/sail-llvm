// Named integer ops from the Sail prelude: `abs_int`, `min`, `max`,
// `negate`, `pow2`. Mostly sanity — but also specifically calls
// `shl_int` and `shr_int`, which sema lists as known builtins.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(abs_int(-7));       // 7
  print_int(abs_int(5));        // 5
  print_int(min(3, 8));         // 3
  print_int(max(3, 8));         // 8
  print_int(negate(4));         // -4
  print_int(pow2(10));          // 1024
  print_int(shl_int(1, 5));     // 32
  print_int(shr_int(256, 3))    // 32
}

// EXPECT:
// 7
// 5
// 3
// 8
// -4
// 1024
// 32
// 32
