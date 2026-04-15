// Top-level let constants with negative initializers. Sema's
// let_const_value table only handled bare IntLit / BitsLit / Var
// initializers, so `let MIN : int = -100` (parsed as 0 - 100) gave
// MIN = 0 and propagated downstream.

default Order dec

$include <prelude.sail>
let MAX : int = 100
let MIN : int = -100
let NEG : int = 0 - 50

val main : unit -> unit

function main() = {
  print_int(MAX);
  print_int(MIN);
  print_int(NEG);
  print_int(MAX + MIN);
  print_int(MAX - MIN)
}

// EXPECT:
// 100
// -100
// -50
// 0
// 200
