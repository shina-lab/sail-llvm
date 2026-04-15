// Regression from sail-x86 guest execution: an 8-bit partial-register
// update performed through a polymorphic helper:
//   GPR[r][os - 1 .. 0] = x
// failed to update the underlying 64-bit register when called with os=8.
//
// In the real boot failure this surfaced as guest `or $0xff, %al`
// behaving like a no-op/zero-extend mishmash instead of preserving the
// upper bits of RAX. The minimal shape is a bits(64) register vector plus
// a polymorphic low-slice writer.

default Order dec

$include <prelude.sail>
type gpr_idx = range(0, 0)
struct GPRRef = { gpr_idx : gpr_idx }

register GPR : vector(1, dec, bits(64)) = [0x0]

val read_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef) -> bits('os)
function read_gpr_ref(os, r) = GPR[r.gpr_idx][os - 1 .. 0]

val write_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef, bits('os)) -> unit
function write_gpr_ref(os, r, x) = GPR[r.gpr_idx][os - 1 .. 0] = x

val main : unit -> unit

function main() = {
  let dest = struct { gpr_idx = 0 };
  GPR[0] = 0x137c;
  write_gpr_ref(8, dest, 0xff);
  print_bits(GPR[0]);
  print_endline("")
}

// EXPECT:
// 0x00000000000013FF
