// `pure { e }` is a Sail expression that asserts the inner block
// is pure even when its caller signature would require effects. We
// don't track effects yet, so the parser unwraps the pure wrapper
// to its inner block — semantically a no-op.

default Order dec

$include <prelude.sail>
function compute(x : int) -> int = pure {
  let y = x + 1;
  let z = y * 2;
  z - 3
}

function trivial(x : int) -> int = pure x

val main : unit -> unit

function main() = {
  print_int(compute(5));    // ((5+1)*2)-3 = 9
  print_int(compute(0));    // ((0+1)*2)-3 = -1
  print_int(trivial(42))    // 42
}

// EXPECT:
// 9
// -1
// 42
