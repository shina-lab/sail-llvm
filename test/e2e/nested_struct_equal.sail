default Order dec
$include <prelude.sail>

struct Inner = { v : int }
struct Outer = { a : Inner, b : int }

val main : unit -> unit
function main() = {
  let x : Outer = struct { a = struct { v = 1 }, b = 2 };
  let y : Outer = struct { a = struct { v = 1 }, b = 2 };
  let z : Outer = struct { a = struct { v = 99 }, b = 2 };
  if x == y then print_endline("x=y") else print_endline("x!=y");
  if x == z then print_endline("x=z") else print_endline("x!=z")
}

// EXPECT:
// x=y
// x!=z
