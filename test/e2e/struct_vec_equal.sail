default Order dec
$include <prelude.sail>

struct S = { v : vector(3, int), tag : int }

val main : unit -> unit
function main() = {
  let a : S = struct { v = [1, 2, 3], tag = 0 };
  let b : S = struct { v = [1, 2, 3], tag = 0 };
  let c : S = struct { v = [1, 2, 9], tag = 0 };
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c")
}

// EXPECT:
// a=b
// a!=c
