default Order dec
$include <prelude.sail>

type word_size : Int = 32
type xlen = word_size
type xlenbits = bits(xlen)

val main : unit -> unit
function main() = {
  let a : xlenbits = 0xABCDEF01;
  print_bits(a);    // 0xABCDEF01 (32-bit)

  // Use transitively via xlen
  let b : bits(xlen) = 0xDEADBEEF;
  print_bits(b);    // 0xDEADBEEF

  // Use word_size directly
  let c : bits(word_size) = 0x12345678;
  print_bits(c)     // 0x12345678
}

// EXPECT:
// 0xABCDEF01
// 0xDEADBEEF
// 0x12345678
