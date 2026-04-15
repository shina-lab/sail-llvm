default Order dec

$include <prelude.sail>
function add2(a : int, b : int) -> int = a + b

function sum_to(n : int) -> int = {
  let r = n * (n + 1) / 2;
  r
}

val main : unit -> unit

function main() = {
  let x = add2(2, 3);
  print_int(x);
  let y = sum_to(10);
  print_int(y)
}

// EXPECT:
// 5
// 55
