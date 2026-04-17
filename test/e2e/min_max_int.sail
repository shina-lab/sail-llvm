// min_int / max_int — return the min / max of two ints. sema
// lists these as known builtins; there is an already-wired `min` /
// `max` extern but the _int-suffixed names go through the normal
// call dispatch.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(min_int(3, 8));   // 3
  print_int(min_int(-5, 2));  // -5
  print_int(max_int(3, 8));   // 8
  print_int(max_int(-5, 2))   // 2
}

// EXPECT:
// 3
// -5
// 8
// 2
