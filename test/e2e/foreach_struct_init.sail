// Initialise a register-vector of structs from a foreach loop
// where each element's value depends on the loop index. The
// loop body builds an inline StructLit using the iteration
// variable, then writes through pts[i] = ....

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }
register pts : vector(8, dec, Pt)

val main : unit -> unit

function main() = {
  foreach (i from 0 to 7) {
    pts[i] = struct { x = i, y = i * i }
  };
  foreach (i from 0 to 7) {
    print_int(pts[i].x);
    print_int(pts[i].y)
  }
}

// EXPECT:
// 0
// 0
// 1
// 1
// 2
// 4
// 3
// 9
// 4
// 16
// 5
// 25
// 6
// 36
// 7
// 49
