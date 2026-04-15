default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let hi : bits(64) = 0x0000000000000001;
  let lo : bits(64) = 0xDEADBEEFCAFEBABE;
  let x : bits(128) = hi @ lo;
  print_bits(x)
}

// EXPECT:
// 0x0000000000000001DEADBEEFCAFEBABE
