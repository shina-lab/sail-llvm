default Order dec
$include <prelude.sail>

bitfield Insn : bits(32) = {
  op    : 31 .. 26,
  rd    : 25 .. 21
}

val main : unit -> unit
function main() = {
  let i : Insn = Mk_Insn(0xDEADBEEF);
  print_bits(i.bits)
}

// EXPECT:
// 0xDEADBEEF
