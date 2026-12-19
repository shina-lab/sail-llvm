default Order dec
$include <prelude.sail>

type extended = bits(80)
let VALUE : extended = 0xABCD8000000000000001
let WIDE : bits(256) = 0xFEDCBA9876543210_0000000000000000_0000000000000000_0000000000001234

val main : unit -> unit
function main() = {
  print_bits(VALUE[79 .. 64]);
  print_bits(WIDE[255 .. 192])
}

// EXPECT:
// 0xABCD
// 0xFEDCBA9876543210
