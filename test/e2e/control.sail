default Order dec

$include <prelude.sail>
function abs(x : int) -> int =
  if x < 0 then -x else x

function max(a : int, b : int) -> int =
  if a >= b then a else b

val main : unit -> unit

function main() = {
  print_int(abs(-7));
  print_int(abs(3));
  print_int(max(10, 20));
  print_int(max(20, 10))
}

// EXPECT:
// 7
// 3
// 20
// 20
