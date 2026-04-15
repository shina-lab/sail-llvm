// When a function with implicit('n) is called with a Var whose value
// is known at compile time (via local_const_int_), the typevar binding
// for 'n must be resolved so the return type is correctly specialized.
//
// Bug: the typevar binding pass only checked IntLit args, not Vars
// with known constant values. This made read_gpr(os, b) return FInt
// instead of bits(16) when os was a compile-time constant Var.

default Order dec

$include <prelude.sail>
register R : vector(4, bits(64))

val write_reg : forall 'os, 'os in {16, 64}. (implicit('os), int, bits('os)) -> unit
function write_reg(os, idx, v) = match os {
  16 => R[idx] = R[idx][63..16] @ v,
  64 => R[idx] = v,
  _  => ()
}

val read_reg : forall 'os, 'os in {16, 64}. (implicit('os), int) -> bits('os)
function read_reg(os, idx) = match os {
  16 => R[idx][15..0],
  64 => R[idx],
  _  => zeros()
}

overload v = {read_reg, write_reg}

// os is a parameter with a known constant value at each call site,
// but it's a Var in the body, not an IntLit.
function xchg(a : int, b : int, os : {16, 64}) -> unit = {
  let temp = v(os, a);
  v(a) = v(os, b);
  v(b) = temp
}

val main : unit -> unit

function main() -> unit = {
  R[0] = 0xAAAAAAAAAAAA1234;
  R[1] = 0xBBBBBBBBBBBB5678;

  xchg(0, 1, 16);

  print_bits(R[0]);
  print_bits(R[1]);
}

// EXPECT:
// 0xAAAAAAAAAAAA5678
// 0xBBBBBBBBBBBB1234
