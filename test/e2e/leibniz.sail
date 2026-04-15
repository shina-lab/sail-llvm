// Compute 4*pi via the Leibniz series in fixed-point arithmetic
// (3 decimal places). The result converges towards 3.1415... as
// the term count grows. Exercises a long-running while loop with
// signed/unsigned int arithmetic and conditional sign flipping.

default Order dec

$include <prelude.sail>
function leibniz(terms : int) -> int = {
  var sum : int = 0;
  var i : int = 0;
  while i < terms do {
    let denom = 2 * i + 1;
    let term = if i % 2 == 0 then 1000 / denom else -(1000 / denom);
    sum = sum + term;
    i = i + 1
  };
  sum * 4
}

val main : unit -> unit

function main() = {
  print_int(leibniz(10));    // 3048
  print_int(leibniz(100));   // 3140
  print_int(leibniz(1000))   // 3148
}

// EXPECT:
// 3048
// 3140
// 3148
