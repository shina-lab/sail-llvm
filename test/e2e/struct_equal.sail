default Order dec
$include <prelude.sail>

struct Point = {
  x : int,
  y : int
}

val main : unit -> unit
function main() = {
  let a : Point = struct { x = 1, y = 2 };
  let b : Point = struct { x = 1, y = 2 };
  let c : Point = struct { x = 3, y = 2 };
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c")
}

// EXPECT:
// a=b
// a!=c
