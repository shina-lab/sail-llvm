default Order dec
$include <prelude.sail>

type xlen : Int = match 1 {
  0 => 16,
  1 => 32,
  _ => 64
}

val main : unit -> unit
function main() = {
  let a : bits(xlen) = 0xDEADBEEF;
  print_bits(a)    // 0xDEADBEEF (32-bit)
}

// EXPECT:
// 0xDEADBEEF
