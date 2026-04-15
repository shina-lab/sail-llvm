// Regression: when no catch arm matched the thrown payload, the
// catch handler block fell through to the join with the result slot
// uninitialized — so the try-as-expression returned 0. Sail's
// semantics in that case is to rethrow so the next enclosing handler
// (or function-level error return) gets a chance.
//
// Fix: in the Try handler, after dispatch_match_arms, replace the
// unconditional `br bb_join` with emit_exception_propagation(payload).
// exn_landing_stack_ has already been popped so the propagation
// targets the *outer* landing pad — exactly the rethrow we want.

default Order dec

$include <prelude.sail>
function f(x : int) -> int = {
  try {
    try {
      if x < 0 then throw 1;
      x
    } catch {
      99 => 100      // doesn't match 1
    }
  } catch {
    n => n * 1000    // outer catches the rethrow
  }
}

// Cross-function rethrow: the inner function's unmatched catch must
// propagate as an error-return so the outer wildcard catch can pick
// it up.
function inner(x : int) -> int = try {
  if x < 0 then throw 7;
  x
} catch {
  99 => 100         // doesn't match 7
}

function safe(x : int) -> int = try { inner(x) } catch { _ => -1 }

val main : unit -> unit

function main() = {
  print_int(f(5));        // 5
  print_int(f(-2));       // 1000
  print_int(safe(5));     // 5
  print_int(safe(-1))     // -1
}

// EXPECT:
// 5
// 1000
// 5
// -1
