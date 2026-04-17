// `eq_anything` / `sail_eq` — polymorphic equality. sema lists
// both; they are the type-level operator == on any type.

default Order dec

$include <prelude.sail>

struct P = { x : int, y : int }

val main : unit -> unit

function main() = {
  // ints
  print_int(if eq_anything(5, 5) then 1 else 0);             // 1
  print_int(if eq_anything(5, 6) then 1 else 0);             // 0
  // bools
  print_int(if eq_anything(true, true) then 1 else 0);       // 1
  print_int(if eq_anything(true, false) then 1 else 0);      // 0
  // bits
  print_int(if eq_anything(0x1 : bits(4), 0x1 : bits(4))
              then 1 else 0);                                // 1
  print_int(if eq_anything(0x1 : bits(4), 0x2 : bits(4))
              then 1 else 0)                                 // 0
}

// EXPECT:
// 1
// 0
// 1
// 0
// 1
// 0
