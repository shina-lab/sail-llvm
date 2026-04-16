default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : bits(3) = 0b101;
  let b : bits(4) = 0xA;
  let c : bits(5) = 0b11001;
  let d : bits(7) = 0b1010101;
  let e : bits(8) = 0xAB;
  print_bits(a);
  print_bits(b);
  print_bits(c);
  print_bits(d);
  print_bits(e)
}

// EXPECT:
// 0b101
// 0xA
// 0b11001
// 0b1010101
// 0xAB
