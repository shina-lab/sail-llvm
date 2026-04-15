// Verify that polymorphic type variables in bits('n) signatures
// resolve to the right width inside the function body.

default Order dec

$include <prelude.sail>
function width_of(x : bits('n)) -> int =
  'n

function bit_count_estimate(x : bits('n)) -> int =
  'n

val main : unit -> unit

function main() = {
  print_int(width_of(0xff));            // bits(8)  -> 8
  print_int(width_of(0xffff));          // bits(16) -> 16
  print_int(width_of(0xdeadbeef));      // bits(32) -> 32
  print_int(bit_count_estimate(0b1));   // bits(1)  -> 1
  print_int(bit_count_estimate(0b1010)) // bits(4)  -> 4
}

// EXPECT:
// 8
// 16
// 32
// 1
// 4
