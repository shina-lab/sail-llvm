default Order dec
$include <prelude.sail>

type xlen : Int = 32
type xlenbits = bits(xlen)

val main : unit -> unit
function main() = {
  let a : xlenbits = 0xDEADBEEF;
  print_bits(a);       // 0xDEADBEEF (32-bit)

  let b : xlenbits = 0x12345678;
  print_bits(b);       // 0x12345678

  // Use bits(xlen) explicitly
  let c : bits(xlen) = 0xABCDEF01;
  print_bits(c)        // 0xABCDEF01
}

// EXPECT:
// 0xDEADBEEF
// 0x12345678
// 0xABCDEF01
