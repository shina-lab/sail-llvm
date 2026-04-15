// `try { ... } catch { ... }` as a value-producing expression. The
// previous lowering returned the body's pre-throw value on the catch
// path (effectively garbage), so the catch arm's body was lost. Both
// the success and catch paths now flow through a shared result slot.

default Order dec

$include <prelude.sail>
function risky(x : int) -> int = {
  if x < 0 then throw 99;
  x * 2
}

function describe(x : int) -> int =
  try { risky(x) } catch {
    n => n + 1
  }

val main : unit -> unit

function main() = {
  // Success path: returns x * 2.
  print_int(describe(5));    // 10
  print_int(describe(0));    // 0
  print_int(describe(7));    // 14

  // Catch path: returns payload + 1.
  print_int(describe(-1));   // 100
  print_int(describe(-100)); // 100  (payload is the literal 99)

  // Inline let-bound try-as-expression with a wildcard catch.
  let r : int = try { risky(-1) } catch { _ => -42 };
  print_int(r)               // -42
}

// EXPECT:
// 10
// 0
// 14
// 100
// 100
// -42
