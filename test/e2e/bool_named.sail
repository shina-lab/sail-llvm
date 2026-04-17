// Named boolean builtins: `and_bool`, `or_bool`, `not_bool`.
// Sema lists all three. `not_bool` has an intrinsic lowering path
// already; `and_bool` / `or_bool` are expected to behave like
// the short-circuiting `&&` / `||` per the prelude docs.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(if and_bool(true, true) then 1 else 0);    // 1
  print_int(if and_bool(true, false) then 1 else 0);   // 0
  print_int(if or_bool(false, true) then 1 else 0);    // 1
  print_int(if or_bool(false, false) then 1 else 0);   // 0
  print_int(if not_bool(true) then 1 else 0);          // 0
  print_int(if not_bool(false) then 1 else 0)          // 1
}

// EXPECT:
// 1
// 0
// 1
// 0
// 0
// 1
