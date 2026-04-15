// `internal_error(msg)` Sail prelude builtin. Aborts the process
// with the given message — used by specs for "this branch is
// unreachable in well-formed inputs" cases.
//
// This test only exercises the success path (the wildcard arm
// is never selected). The abort path is verified manually:
// running the same function with f(7) prints
// `sail: internal error: <msg>` to stderr and exits with SIGABRT.

default Order dec

$include <prelude.sail>
function f(x : int) -> int = match x {
  0 => 100,
  1 => 200,
  2 => 300,
  _ => internal_error("not implemented")
}

val main : unit -> unit

function main() = {
  print_int(f(0));
  print_int(f(1));
  print_int(f(2))
}

// EXPECT:
// 100
// 200
// 300
