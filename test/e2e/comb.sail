// Combinations C(n, k) computed via iterative factorial. Three
// nested while-loop calls per invocation, then division.
// Validates the iterative factorial helper composes correctly.

default Order dec

$include <prelude.sail>
function fact_iter(n : int) -> int = {
  var r : int = 1;
  var i : int = 2;
  while i <= n do {
    r = r * i;
    i = i + 1
  };
  r
}

function comb(n : int, k : int) -> int =
  fact_iter(n) / (fact_iter(k) * fact_iter(n - k))

val main : unit -> unit

function main() = {
  print_int(comb(5, 2));   // 10
  print_int(comb(10, 4));  // 210
  print_int(comb(6, 3));   // 20
  print_int(comb(8, 0));   // 1
  print_int(comb(8, 8))    // 1
}

// EXPECT:
// 10
// 210
// 20
// 1
// 1
