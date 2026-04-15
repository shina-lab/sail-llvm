default Order dec

$include <prelude.sail>
// Regression: a tuple-typed `match` result was being widened from
// `(bits(32), bit)` to `(int, bit)` before writeback through a GPRRef.
// That made the specialized `write_gpr_ref(32, ...)` path call the
// generic `write_gpr(int, int)` helper and silently lose the 32-bit result.

type gpr_idx = range(0, 15)
struct GPRRef = { gpr_idx : gpr_idx, has_rex : bool }

register GPR : vector(16, dec, bits(64)) = [
  0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0
]

val read_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = match os {
  8  => GPR[idx][7..0],
  16 => GPR[idx][15..0],
  32 => GPR[idx][31..0],
  64 => GPR[idx]
}

val write_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, x) = match os {
  8  => GPR[idx] = GPR[idx][63..8] @ x,
  16 => GPR[idx] = GPR[idx][63..16] @ x,
  32 => GPR[idx] = zero_extend(x),
  64 => GPR[idx] = x
}

val read_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef) -> bits('os)
function read_gpr_ref(os, r) = {
  let idx = r.gpr_idx;
  if os == 8 then {
    if ~(r.has_rex) & 4 <= idx & idx <= 7 then
      GPR[idx - 4][15..8]
    else
      GPR[idx][7..0]
  } else {
    read_gpr(idx)
  }
}

val write_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef, bits('os)) -> unit
function write_gpr_ref(os, r, x) = {
  let idx = r.gpr_idx;
  if os == 8 then {
    if ~(r.has_rex) & 4 <= idx & idx <= 7 then
      GPR[idx - 4][15..8] = x
    else
      GPR[idx][7..0] = x
  } else {
    write_gpr(idx, x)
  }
}

overload v = {read_gpr, write_gpr, read_gpr_ref, write_gpr_ref}

function is_zero forall 'n, 'n > 0. (x : bits('n)) -> bit = if x == zeros() then 0b1 else 0b0

function bmi1_like(reg : range(0, 7), src2 : GPRRef, dst : GPRRef) -> unit = {
  let 'os : {32} = 32;
  let src = read_gpr_ref(os, src2);
  let (result, cf) : (bits('os), bit) = match reg {
    2 => ((src - 1) ^ src, is_zero(src)),
    _ => (src, 0b0)
  };
  let _ = cf;
  write_gpr_ref(os, dst, result)
}

val main : unit -> unit

function main() -> unit = {
  GPR[6] = 0x0000000080000000;
  bmi1_like(2,
    struct { gpr_idx = 6, has_rex = false },
    struct { gpr_idx = 6, has_rex = false });
  assert(GPR[6] == 0x00000000FFFFFFFF, "bad32")
}

// EXPECT:
