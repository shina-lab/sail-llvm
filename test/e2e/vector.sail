// Tiny test for vector access. The val spec gives us a 4-element
// integer vector parameter; we just read elements with literal and
// computed indices.

default Order dec

$include <prelude.sail>
val sum_first_three : vector(4, dec, int) -> int
function sum_first_three(v) =
  v[0] + v[1] + v[2]

val pick : (vector(4, dec, int), int) -> int
function pick(v, i) =
  v[i]

// Construct vectors via a C extern (Sail surface syntax for vector
// literals isn't part of this minimal test).
val mk : (int, int, int, int) -> vector(4, dec, int)

val main : unit -> unit

function main() = {
  let v = mk(10, 20, 30, 40);
  print_int(sum_first_three(v));   // 60
  print_int(pick(v, 0));            // 10
  print_int(pick(v, 3));            // 40
  print_int(pick(v, 1) + pick(v, 2)) // 50
}

// EXPECT:
// 60
// 10
// 40
// 50
