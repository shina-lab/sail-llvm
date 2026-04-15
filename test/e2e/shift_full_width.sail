default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let x : bits(64) = 0xFFFFFFFFFFFFFFFF;
  let n : int = 64;
  let y : bits(64) = x << n;
  print_bits(y);
  let z : bits(64) = x >> n;
  print_bits(z)
}

// EXPECT:
// 0x0000000000000000
// 0x0000000000000000
