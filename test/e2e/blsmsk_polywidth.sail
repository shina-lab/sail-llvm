default Order dec

$include <prelude.sail>
type gpr_idx = range(0, 15)
type reg_field = range(0, 7)

register GPR : vector(16, dec, bits(64)) = [
  0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0
]

val read_gpr : forall 'os, 'os in {32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = GPR[idx][os - 1 .. 0]

val write_gpr : forall 'os, 'os in {32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, x) = {
  if 'os == 32 then
    GPR[idx] = zero_extend(x)
  else
    GPR[idx][63..0] = x
}

overload v = {read_gpr, write_gpr}

function is_zero forall 'n, 'n > 0. (x : bits('n)) -> bit = if x == zeros() then 0b1 else 0b0
function is_nonzero forall 'n, 'n > 0. (x : bits('n)) -> bit = ~(is_zero(x))

function bmi1_insn(vex_w : bool, reg : reg_field, src2 : gpr_idx, vvvv : gpr_idx) -> unit = {
  let 'os : {32, 64} = if vex_w then 64 else 32;
  let src = v(os, src2);
  let dst : gpr_idx = vvvv;
  let (result, cf) : (bits('os), bit) = match reg {
    1 => ((src - 1) & src,    is_zero(src)),
    2 => ((src - 1) ^ src,    is_zero(src)),
    3 => ((~(src) + 1) & src, is_nonzero(src)),
    _ => (src, 0b0)
  };
  let _ = cf;
  v(dst) = result
}

val main : unit -> unit

function main() -> unit = {
  GPR[6] = 0x0000000080000000;
  bmi1_insn(false, 2, 6, 6);
  assert(GPR[6] == 0x00000000FFFFFFFF, "bad32");

  GPR[7] = 0x8000000000000000;
  bmi1_insn(true, 2, 7, 7);
  assert(GPR[7] == 0xFFFFFFFFFFFFFFFF, "bad64")
}

// EXPECT:
