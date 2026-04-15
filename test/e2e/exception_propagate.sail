// Throw propagates through a chain of may-throw helpers.
// Each of `a`, `b`, `c` becomes {int, i64} at the SIR level. Each
// call site between them gets an inline status check + branch to
// the caller's exit-with-error block. Only `main` catches; the
// wildcard catch makes `main` itself non-throwing.

default Order dec

$include <prelude.sail>
function a() -> int = {
  print_endline("entered a");
  throw 11
}

function b() -> int = {
  print_endline("entered b");
  let v = a() in
  print_endline("after a (unreachable)");
  v + 1
}

function c() -> int = {
  print_endline("entered c");
  let v = b() in
  print_endline("after b (unreachable)");
  v + 2
}

val main : unit -> unit

function main() = {
  print_endline("calling c");
  try {
    let _ = c() in
    print_endline("caller unreachable")
  } catch {
    _ => print_endline("caught at top")
  };
  print_endline("done")
}

// EXPECT:
// calling c
// entered c
// entered b
// entered a
// caught at top
// done
