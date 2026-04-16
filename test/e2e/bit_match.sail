default Order dec
$include <prelude.sail>

val classify_bit : bit -> int
function classify_bit(b) = match b {
  bitzero => 0,
  bitone => 1
}

val main : unit -> unit
function main() = {
  print_int(classify_bit(bitzero));
  print_int(classify_bit(bitone))
}

// EXPECT:
// 0
// 1
