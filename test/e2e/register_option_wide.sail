default Order dec
$include <prelude.sail>

type block = bits(256)
register r : option(block) = None()

function top() -> bits(8) = match r {
  Some(v) => v[255..248],
  None() => 0x00
}

val main : unit -> unit
function main() = {
  print_int(unsigned(top()));
  r = Some(0xAB00000000000000000000000000000000000000000000000000000000000000);
  print_int(unsigned(top()));
  r = None();
  print_int(unsigned(top()))
}

// EXPECT:
// 0
// 171
// 0
