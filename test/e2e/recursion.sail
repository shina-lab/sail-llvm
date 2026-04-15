default Order dec

$include <prelude.sail>
function fact(n : int) -> int =
  if n <= 1 then 1 else n * fact(n - 1)

function fib(n : int) -> int =
  if n < 2 then n else fib(n - 1) + fib(n - 2)

val main : unit -> unit

function main() = {
  print_int(fact(10));
  print_int(fib(20))
}

// EXPECT:
// 3628800
// 6765
