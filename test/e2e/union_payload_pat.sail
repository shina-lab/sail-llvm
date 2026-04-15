// Union variant pattern with payload sub-patterns. The constructor
// pattern previously only checked the tag, so two arms with the
// same constructor but different literal payloads matched the same
// scrutinee — Reg(0) and Reg(1) both took the Reg(0) branch.

default Order dec

$include <prelude.sail>
union Op = {
  Imm : int,
  Reg : int,
  Mem : (int, int)
}

function eval(o : Op, regs : (int, int)) -> int = {
  let (r0, r1) = regs;
  match o {
    Imm(v)      => v,
    Reg(0)      => r0,
    Reg(_)      => r1,
    Mem(b, off) => b * 100 + off
  }
}

val main : unit -> unit

function main() = {
  print_int(eval(Imm(42), (10, 20)));
  print_int(eval(Reg(0), (10, 20)));
  print_int(eval(Reg(1), (10, 20)));
  print_int(eval(Mem(3, 7), (10, 20)))
}

// EXPECT:
// 42
// 10
// 20
// 307
