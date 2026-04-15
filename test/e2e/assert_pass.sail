// Sail prelude `assert(cond, msg)` — success path. The runtime
// provides sail_assert; the parser desugars `assert(...)` to it.
// A satisfied assertion is a no-op and the function continues.

default Order dec

$include <prelude.sail>
function f(x : int) -> int = {
  assert(x > 0, "must be positive");
  x + 1
}

val main : unit -> unit

function main() = {
  print_int(f(1));
  print_int(f(5));
  print_int(f(100))
}

// EXPECT:
// 2
// 6
// 101
