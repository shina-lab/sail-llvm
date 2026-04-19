// Regression: sail-x86's real-mode Linux setup code begins with
//   cmp dx, ax
// where both 16-bit operands are 0x1000. The failing path runs through
// width-polymorphic register/RM helpers before calling alu_compute(..., os).
// A direct flag helper test passed; this shape is the minimal one that
// matches the emulator path closely enough to catch the miscompile.

default Order dec

$include <prelude.sail>

type gpr_idx = range(0, 1)
struct GPRRef = { gpr_idx : gpr_idx, has_rex : bool }
union RM = { RM_reg : GPRRef }

register GPR : vector(2, dec, bits(64)) = [0x0, 0x0]

bitfield Flags : bits(8) = {
  zf : 0 .. 0
}

register flags : Flags

enum ALUOp = { ALU_CMP }

val read_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = GPR[idx][os - 1 .. 0]

val read_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef) -> bits('os)
function read_gpr_ref(os, r) = read_gpr(r.gpr_idx)

val read_rm_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), RM) -> bits('os)
function read_rm_val(os, rm) =
  match rm {
    RM_reg(r) => read_gpr_ref(r)
  }

overload v = {read_gpr, read_gpr_ref, read_rm_val}

val update_SF_ZF_PF : forall 'n, 'n >= 8. bits('n) -> unit
function update_SF_ZF_PF(result) = {
  let zf_wide : bits('n + 1) = (0b0 @ result) - 1;
  flags.zf = zf_wide['n]
}

val update_flags_sub : forall 'n, 'n >= 8. (bits('n), bits('n), bits('n)) -> unit
function update_flags_sub(result, a, b) = {
  let _ = (a, b);
  update_SF_ZF_PF(result)
}

val alu_compute : forall 'os, 'os in {8, 16, 32, 64}. (ALUOp, bits('os), bits('os), int('os)) -> (bits('os), bool)
function alu_compute(op, a, b, os) = {
  let _ = (op, os);
  let result = a - b;
  update_flags_sub(result, a, b);
  (result, false)
}

val exec_alu_rm_reg : (ALUOp, RM, GPRRef, {8, 16, 32, 64}) -> unit
function exec_alu_rm_reg(op, dest, reg, os) = {
  let a = v(os, dest);
  let b = v(os, reg);
  let _ = alu_compute(op, a, b, os);
  ()
}

val main : unit -> unit

function main() = {
  flags = Mk_Flags(0x00);
  GPR[0] = 0x1000;
  GPR[1] = 0x1000;
  let dx : GPRRef = struct { gpr_idx = 0, has_rex = false };
  let ax : GPRRef = struct { gpr_idx = 1, has_rex = false };
  exec_alu_rm_reg(ALU_CMP, RM_reg(dx), ax, 16);
  print_bits(flags.zf)
}

// EXPECT:
// 0b1
