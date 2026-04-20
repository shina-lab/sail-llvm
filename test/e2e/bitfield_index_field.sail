// `bf[FIELD_NAME]` is Sail shorthand for extracting a named slice
// from a bitfield value, producing bits(hi-lo+1) for that field.
// The parser emits ExprKind::Index with idx_lo = Var(FIELD_NAME).
// Without a sema case for this shape the call-site type of such an
// expression defaulted to Unknown, which broke downstream type-
// directed dispatch (notably the mapping-call forward/backward
// redirect, which relies on a concrete arg type to choose the
// direction — sail-riscv: `encdec_cbie(menvcfg[CBIE])`).

default Order dec

$include <prelude.sail>

enum op_t = { OP_A, OP_B, OP_C }

mapping encdec_op : op_t <-> bits(2) = {
  OP_A <-> 0b00,
  OP_B <-> 0b01,
  OP_C <-> 0b11,
  backwards 0b10 => exit(),
}

bitfield Cfg : bits(8) = {
  OP : 5 .. 4,
}

register cfg : Cfg

// `cfg[OP]` must type-check as bits(2), so the encdec_op call below
// resolves to the _backwards direction and returns op_t.
function test() -> unit = {
  let op : op_t = encdec_op(cfg[OP]);
  match op {
    OP_A => print_endline("A"),
    OP_B => print_endline("B"),
    OP_C => print_endline("C"),
  }
}

val main : unit -> unit

function main() = {
  cfg = Mk_Cfg(0x00);
  test();
  cfg = Mk_Cfg(0x10);
  test();
  cfg = Mk_Cfg(0x30);
  test()
}

// EXPECT:
// A
// B
// C
