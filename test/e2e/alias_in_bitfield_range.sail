default Order dec
$include <prelude.sail>

type hi_bit : Int = 31
type lo_bit : Int = 16

bitfield Reg : bits(32) = {
  high : hi_bit .. lo_bit,
  low  : 15 .. 0
}

val main : unit -> unit
function main() = {
  var r : Reg = Mk_Reg(0x12345678);
  print_bits(r.high);     // 0x1234
  print_bits(r.low);      // 0x5678

  r[high] = 0xCAFE;
  r[low] = 0xBABE;
  print_bits(r.bits)      // 0xCAFEBABE
}

// EXPECT:
// 0x1234
// 0x5678
// 0xCAFEBABE
