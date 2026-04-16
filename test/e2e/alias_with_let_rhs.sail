default Order dec
$include <prelude.sail>

type xlen : Int = { let base : int = 16; base * 2 }

val main : unit -> unit
function main() = {
  let a : bits(xlen) = 0xDEADBEEF;
  print_bits(a)    // 0xDEADBEEF (32-bit)
}

// EXPECT:
// 0xDEADBEEF
