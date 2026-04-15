// Sail structs have value semantics. \`let p2 = p1\` copies the
// struct (or rather, p2 is a fresh binding that observes the
// same value); a subsequent struct update on p2 produces a new
// p3 without changing p1 or p2.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }

val main : unit -> unit

function main() = {
  let p1 = struct { x = 1, y = 2 };
  let p2 = p1;
  let p3 = { p2 with x = 100 };
  print_int(p1.x); print_int(p1.y);
  print_int(p2.x); print_int(p2.y);
  print_int(p3.x); print_int(p3.y)
}

// EXPECT:
// 1
// 2
// 1
// 2
// 100
// 2
