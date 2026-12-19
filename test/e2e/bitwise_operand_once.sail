// A read-and-clear operation must supply its first result to the bitwise
// operator. Evaluating it again loses pending status flags.
default Order dec
$include <prelude.sail>

register pending : bits(6) = 0b000000

function take() -> bits(6) = {
  let saved = pending;
  pending = 0b000000;
  saved
}

val main : unit -> unit
function main() = {
  pending = 0b101010;
  print_int(unsigned(take() & 0b001111));
  pending = 0b110000;
  print_int(unsigned(take() | 0b000011))
}

// EXPECT:
// 10
// 51
