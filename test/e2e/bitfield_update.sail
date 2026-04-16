default Order dec
$include <prelude.sail>

bitfield Insn : bits(32) = {
  op    : 31 .. 26,
  rs    : 25 .. 21,
  rt    : 20 .. 16,
  imm   : 15 .. 0
}

val main : unit -> unit
function main() = {
  let i : Insn = Mk_Insn(0x23456789);
  print_bits(i.op);
  print_bits(i.rs);
  print_bits(i.rt);
  print_bits(i.imm);
  let j : Insn = [i with imm = 0xABCD];
  print_bits(j.imm);
  print_bits(j.op);
  let k : Insn = [j with op = 0b111111];
  print_bits(k.op);
  print_bits(k.imm)
}

// EXPECT:
// 0b001000
// 0b11010
// 0b00101
// 0x6789
// 0xABCD
// 0b001000
// 0b111111
// 0xABCD
