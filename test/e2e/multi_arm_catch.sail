// Regression: try { ... } catch { p1 => b1, p2 => b2, ... } only
// ever ran the first arm. The catch handler block lowered every
// arm's pattern bindings into the same scope (no scope reset
// between arms) and unconditionally executed e->arms[0]'s body
// regardless of whether the payload matched its pattern. The
// other arms were dead code.
//
// Fix: dispatch the catch arms with the same test_pattern +
// cond_br shape as the regular ExprKind::Match handler. Each arm
// gets a fresh saved_locals snapshot, runs its pattern test, and
// branches to its body block on success or to a "next arm"
// fall-through block on failure. Wildcard arms catch the
// otherwise-unmatched cases at the end.

default Order dec

$include <prelude.sail>
function risky(x : int) -> int = {
  if x == 1 then throw 100;
  if x == 2 then throw 200;
  if x == 3 then throw 300;
  x
}

function describe(x : int) -> int = try { risky(x) } catch {
  100 => 1000,
  200 => 2000,
  n   => n * 10
}

val main : unit -> unit

function main() = {
  print_int(describe(1));   // 1000 — literal arm 1 fires
  print_int(describe(2));   // 2000 — literal arm 2 fires
  print_int(describe(3));   // 3000 — wildcard binds n=300, returns 3000
  print_int(describe(7))    // 7    — no throw, success path
}

// EXPECT:
// 1000
// 2000
// 3000
// 7
