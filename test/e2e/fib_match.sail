// Recursive fib using match.

default Order dec

$include <prelude.sail>
function fib(n : int) -> int =
  match n {
    0 => 0,
    1 => 1,
    _ => fib(n - 1) + fib(n - 2),
  }

val main : unit -> unit

function main() = {
  print_int(fib(0));
  print_int(fib(1));
  print_int(fib(5));
  print_int(fib(10));
  print_int(fib(15))
}

// EXPECT:
// 0
// 1
// 5
// 55
// 610
