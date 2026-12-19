default Order dec
$include <prelude.sail>

struct Pair = { lengths : bits(3), count : int }

function wrap(n : int) -> option(Pair) =
  Some(struct { lengths = 0b111, count = n })

val main : unit -> unit
function main() = match wrap(42) {
  Some(p) => { print_int(unsigned(p.lengths)); print_int(p.count) },
  None() => print_int(-1)
}

// EXPECT:
// 7
// 42
