// `eq_string` — sema lists this as a known builtin; it's the bare
// name form of `==` on strings. The `==` operator already routes
// string equality through sail_string_eq.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(if eq_string("hello", "hello") then 1 else 0);   // 1
  print_int(if eq_string("hello", "world") then 1 else 0);   // 0
  print_int(if eq_string("", "") then 1 else 0)              // 1
}

// EXPECT:
// 1
// 0
// 1
