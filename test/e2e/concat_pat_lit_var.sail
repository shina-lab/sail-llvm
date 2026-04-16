default Order dec
$include <prelude.sail>

val extract_low : bits(16) -> bits(8)
function extract_low(x) = match x {
  0xDE @ lo => lo,
  _ => 0x00
}

val main : unit -> unit
function main() = {
  print_bits(extract_low(0xDEAD));
  print_bits(extract_low(0xDE42));
  print_bits(extract_low(0xABCD))
}

// EXPECT:
// 0xAD
// 0x42
// 0x00
