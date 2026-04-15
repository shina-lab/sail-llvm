// Mini x86 addressing mode resolver. Models four common modes
// (immediate, register, base+displacement, base+index*scale)
// as a 4-variant union with payloads of arity 1, 1, 2, and 3.
// Combines tuple destructuring of a function arg, multi-variant
// union match with literal sub-patterns, and arithmetic on the
// extracted payloads — the cross-section of features sail-x86's
// effective-address computation uses.

default Order dec

$include <prelude.sail>
union AddrMode = {
  Imm    : int,
  Reg    : int,
  Mem    : (int, int),
  IdxMem : (int, int, int)
}

function compute_addr(am : AddrMode, regs : (int, int)) -> int = {
  let (r0, r1) = regs;
  match am {
    Imm(v)          => v,
    Reg(0)          => r0,
    Reg(1)          => r1,
    Reg(_)          => 0,
    Mem(b, off)     => b + off,
    IdxMem(b, i, s) => b + i * s
  }
}

val main : unit -> unit

function main() = {
  print_int(compute_addr(Imm(42), (10, 20)));
  print_int(compute_addr(Reg(0), (10, 20)));
  print_int(compute_addr(Reg(1), (10, 20)));
  print_int(compute_addr(Mem(100, 5), (0, 0)));
  print_int(compute_addr(IdxMem(100, 4, 2), (0, 0)))
}

// EXPECT:
// 42
// 10
// 20
// 105
// 108
