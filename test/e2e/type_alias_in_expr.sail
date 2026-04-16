default Order dec
$include <prelude.sail>

type xlen : Int = 32
type xlenbits = bits(xlen)

val zero_xlenbits : unit -> xlenbits
function zero_xlenbits() = sail_zeros(xlen)

val ones_xlenbits : unit -> xlenbits
function ones_xlenbits() = sail_ones(xlen)

val extend_to_xlen : bits(8) -> xlenbits
function extend_to_xlen(b) = zero_extend(b, xlen)

val main : unit -> unit
function main() = {
  print_bits(zero_xlenbits());   // 0x00000000
  print_bits(ones_xlenbits());   // 0xFFFFFFFF
  print_bits(extend_to_xlen(0xAB))  // 0x000000AB
}

// EXPECT:
// 0x00000000
// 0xFFFFFFFF
// 0x000000AB
