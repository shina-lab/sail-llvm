// Match on a tuple of bool comparisons. Builds the (bool, bool)
// pair on the fly, no explicit case-on-comparisons.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }

function quadrant(p : Pt) -> int =
  match (p.x > 0, p.y > 0) {
    (true, true) => 1,
    (false, true) => 2,
    (false, false) => 3,
    (true, false) => 4
  }

val main : unit -> unit

function main() = {
  print_int(quadrant(struct { x = 5, y = 5 }));
  print_int(quadrant(struct { x = -5, y = 5 }));
  print_int(quadrant(struct { x = -5, y = -5 }));
  print_int(quadrant(struct { x = 5, y = -5 }))
}

// EXPECT:
// 1
// 2
// 3
// 4
