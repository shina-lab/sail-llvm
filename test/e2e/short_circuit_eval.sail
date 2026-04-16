default Order dec
$include <prelude.sail>

register SIDE_COUNT : int

val side : bool -> bool
function side(b) = {
  SIDE_COUNT = SIDE_COUNT + 1;
  b
}

val main : unit -> unit
function main() = {
  SIDE_COUNT = 0;
  // If Sail short-circuits, side(true) runs but side(...) in the right
  // side of || doesn't get called
  let r : bool = true || side(false);
  print_int(SIDE_COUNT);  // 0 if short-circuit, 1 if not

  SIDE_COUNT = 0;
  // Both required without short-circuit
  let r2 : bool = side(true) && side(true);
  print_int(SIDE_COUNT)  // 2
}

// EXPECT:
// 0
// 2
