default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : vector(2, vector(2, int)) = [[1, 2], [3, 4]];
  let b : vector(2, vector(2, int)) = [[1, 2], [3, 4]];
  let c : vector(2, vector(2, int)) = [[1, 2], [3, 5]];
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c")
}

// EXPECT:
// a=b
// a!=c
