// Regression: `let MySome(x) = MySome(42)` (a refutable constructor
// pattern in a let binding) silently produced zero for the inner
// name. The Let lowering only handled PatKind::Var and
// PatKind::Tuple; constructor patterns fell through to the no-op
// branch, so the inner variables were never inserted into locals_
// and reads of them returned the SIR builder's const-0 default.
//
// Fix: defer constructor / struct patterns to bind_pattern_locals,
// which already knows how to walk the variant payload.

default Order dec

$include <prelude.sail>
union my_opt = {
  MyNone : unit,
  MySome : int
}

union my_pair = {
  MyPair : (int, int)
}

function f() -> int = {
  let MySome(x) = MySome(42);
  x
}

function g() -> int = {
  let MyPair(a, b) = MyPair(7, 11);
  a * 100 + b
}

val main : unit -> unit

function main() = {
  print_int(f());   // 42
  print_int(g())    // 711
}

// EXPECT:
// 42
// 711
