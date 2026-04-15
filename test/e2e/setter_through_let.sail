// Bug from sail-x86's exec_alu_acc_imm: a setter form whose RHS
// comes from a tuple-destructured `let` (the result of an
// alu_compute call) ended up calling the setter with `i64 0` for
// the value instead of the actual ALU result. The smoke harness's
// `add al, 0x03` left GPR[0] unchanged because the writeback
// dropped its value.
//
// Minimal repro: tuple-destructure inside a function whose
// follow-up writes a register via a setter overload alternative.

default Order dec

$include <prelude.sail>
register V : vector(2, bits(64))

val read_v : forall 'os, 'os in {8, 64}. (implicit('os), int) -> bits(64)
function read_v(os, idx) = V[idx]

val write_v : forall 'os, 'os in {8, 64}. (implicit('os), int, bits(64)) -> unit
function write_v(os, idx, x) = { V[idx] = x }

overload v = {read_v, write_v}

val pair : bits(64) -> (bits(64), bool)
function pair(x) = (x + 0x100, true)

val main : unit -> unit

function main() = {
  V[0] = 0x0000000000000005;
  V[1] = 0x0000000000000099;
  let (result, wb) = pair(V[0]);
  if wb then v(0) = result;
  print_int(unsigned(V[0]))    // expect 0x105 = 261
}

// EXPECT:
// 261
