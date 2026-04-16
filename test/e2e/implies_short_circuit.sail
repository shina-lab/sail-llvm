default Order dec
$include <prelude.sail>

register CNT : int

val side : bool -> bool
function side(b) = { CNT = CNT + 1; b }

val main : unit -> unit
function main() = {
  CNT = 0;
  // false ==> X is true regardless of X, so side should not fire
  let r : bool = false ==> side(true);
  print_int(CNT)
}

// EXPECT:
// 0
