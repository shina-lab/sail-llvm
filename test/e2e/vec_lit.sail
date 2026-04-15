// Vector literals in Sail surface syntax: [a, b, c, ...]

default Order dec

$include <prelude.sail>
function pick(v : vector(4, dec, int), i : int) -> int =
  v[i]

val main : unit -> unit

function main() = {
  let v = [11, 22, 33, 44];
  print_int(pick(v, 0));
  print_int(pick(v, 1));
  print_int(pick(v, 2));
  print_int(pick(v, 3));
  let w = [100, 200, 300, 400];
  print_int(pick(w, 2))
}

// EXPECT:
// 11
// 22
// 33
// 44
// 300
