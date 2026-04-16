default Order dec
$include <prelude.sail>

union Op = { Plus : int, Times : int }

struct Expr = { op : Op, v : int }

val main : unit -> unit
function main() = {
  let a : Expr = struct { op = Plus(10), v = 1 };
  let b : Expr = struct { op = Plus(10), v = 1 };
  let c : Expr = struct { op = Plus(99), v = 1 };
  let d : Expr = struct { op = Times(10), v = 1 };
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c");
  if a == d then print_endline("a=d") else print_endline("a!=d")
}

// EXPECT:
// a=b
// a!=c
// a!=d
