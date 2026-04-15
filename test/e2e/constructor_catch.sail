// Repro for the catch arm with constructor pattern: previously the
// `throw Foo(a, b)` value was coerced to a single i64 (dropping the
// tag and field bytes) and the matching `catch { Foo(x, y) => ... }`
// arm silently failed to match — the exception escaped through the
// may-throw return tuple and the harness saw nothing.
//
// Fix: throw stashes the constructor's args in __exn_arg<i> side-band
// globals and propagates only the variant tag through the i64
// payload; the catch arm test_pattern + bind_pattern_locals
// recovers them.

default Order dec

$include <prelude.sail>
union exception = {
  Boom : (int, int),
  Bzzt : int,
}

function may_fail(x : int) -> int = {
  if x == 1 then throw Boom(10, 20);
  if x == 2 then throw Bzzt(99);
  x * 100
}

function classify(x : int) -> int = try may_fail(x) catch {
  Boom(a, b) => a + b,        // 10 + 20 = 30
  Bzzt(n)    => n + 1,        // 99 + 1 = 100
}

val main : unit -> unit

function main() = {
  print_int(classify(5));   // 500 (no throw)
  print_int(classify(1));   // 30  (Boom arm fires, binds a=10 b=20)
  print_int(classify(2))    // 100 (Bzzt arm fires, binds n=99)
}

// EXPECT:
// 500
// 30
// 100
