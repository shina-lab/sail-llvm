default Order dec

$include <prelude.sail>
val get_pair : unit -> (bits(32), bit)
function get_pair() = (0xFFFFFFFF, 0b1)

val main : unit -> unit

function main() -> unit = {
  let (x, y) : (bits(32), bit) = get_pair();
  assert(x == 0xFFFFFFFF, "x");
  assert(y == 0b1, "y")
}

// EXPECT:
