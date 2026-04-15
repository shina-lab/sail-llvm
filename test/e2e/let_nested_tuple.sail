// Regression: nested tuple destructuring in a let binding silently
// produced zero values for the inner names. The let lowering's
// flat tuple-pattern path only handled child patterns that were
// simple Vars; nested PatKind::Tuple children were skipped because
// `cp->name.valid()` is false for a Tuple, leaving the inner
// variables unbound. Reads of the unbound names then returned
// the SIR builder's const-0 default.
//
// Fix: defer to bind_pattern_locals which handles nested tuple /
// constructor / struct patterns recursively.

default Order dec

$include <prelude.sail>
function f() -> int = {
  let outer : ((int, int), int) = ((3, 4), 5);
  let ((a, b), c) = outer;
  a + b + c     // 12
}

function g() -> int = {
  // Three levels of nesting.
  let t : ((int, int), (int, int)) = ((1, 2), (10, 20));
  let ((a, b), (c, d)) = t;
  a + b + c + d  // 33
}

val main : unit -> unit

function main() = {
  print_int(f());
  print_int(g())
}

// EXPECT:
// 12
// 33
