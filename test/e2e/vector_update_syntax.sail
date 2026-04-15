// Test [vec with i = val] bitvector update syntax.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() -> unit = {
  let x : bits(8) = 0x00;
  let y = [x with 0 = bitone];
  print_bits(y)
}

// EXPECT:
// 0x01
