default Order dec
$include <prelude.sail>

bitfield Insn : bits(32) = {
  op   : 31 .. 26,
  imm  : 15 .. 0
}

val main : unit -> unit
function main() = {
  var i : Insn = Mk_Insn(0x00000000);
  i[op] = 0b101010;
  i[imm] = 0x1234;
  print_bits(i.bits)
}

// EXPECT:
// 0xA8001234
