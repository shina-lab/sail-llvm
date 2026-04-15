// Regression: a union variant declared with a tuple payload like
// `Pair : (int, int)` accepts both `Pair(a, b)` and `Pair((a, b))`
// in pattern position. The first form is the standard sugar
// (sema flattens the tuple payload into N fields and the
// constructor pattern has N children); the second form wraps the
// children in an explicit tuple. Pre-fix, the explicit form
// silently bound a and b to zero because the Constructor pattern
// had n_children=1 (the Tuple) but the variant's payload had 2
// fields, so test_pattern's loop ran zero times and
// bind_pattern_locals' loop bound nothing.
//
// Fix: when a Constructor pattern has exactly one child that's a
// PatKind::Tuple whose arity matches the variant's flattened
// payload, walk the inner Tuple's children rather than the wrapper.
// Both test_pattern and bind_pattern_locals now do the unwrap.

default Order dec

$include <prelude.sail>
union shape = {
  Pair    : (int, int),
  Triple  : (int, int, int),
  Single  : int
}

function sum_pair(s : shape) -> int = match s {
  Pair((a, b)) => a + b,
  _            => -1
}

function sum_triple(s : shape) -> int = match s {
  Triple((a, b, c)) => a + b + c,
  _                 => -1
}

function single_val(s : shape) -> int = match s {
  Single(n) => n,
  _         => -1
}

val main : unit -> unit

function main() = {
  print_int(sum_pair(Pair(5, 7)));            // 12
  print_int(sum_pair(Triple(1, 2, 3)));       // -1 (mismatched variant)
  print_int(sum_triple(Triple(10, 20, 30)));  // 60
  print_int(sum_triple(Pair(1, 2)));          // -1
  print_int(single_val(Single(42)))           // 42
}

// EXPECT:
// 12
// -1
// 60
// -1
// 42
