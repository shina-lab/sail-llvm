default Order dec
$include <prelude.sail>

type width = 12
type lo = 4
type offset = -3

val main : unit -> unit
function main() = {
  let addr : bits(width) = 0xABC;
  print_bits(addr[sizeof(width) - 1 .. sizeof(lo)]);
  print_bits(sail_ones(sizeof(width)));
  print_int(sizeof(offset))
}

// EXPECT:
// 0xAB
// 0xFFF
// -3
