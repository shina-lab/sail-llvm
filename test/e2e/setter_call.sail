// Bug from sail-x86: `v(reg) = fetch(1)` (the dispatch handler
// for `MOV r8, imm8`) didn't write through to the underlying GPR
// register. The pattern is a Call-LHS assignment desugared to a
// setter call: `f(args) = rhs` becomes `f(args, rhs)` where `f`
// is an overloaded setter alternative.

default Order dec

$include <prelude.sail>
register R : bits(64)

val read_R  : unit -> bits(64)
function read_R() = R

val write_R : bits(64) -> unit
function write_R(v) = { R = v }

overload R_op = {read_R, write_R}

val main : unit -> unit

function main() = {
  R = 0x1111111111111111;
  R_op() = 0x2222222222222222;  // setter-form: write_R(0x2...)
  print_int(unsigned(R))         // should print 0x2222... = 2459565876494606882
}

// EXPECT:
// 2459565876494606882
