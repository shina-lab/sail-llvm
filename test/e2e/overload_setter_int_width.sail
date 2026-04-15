// Bug from sail-x86: an unannotated integer temporary produced by
// `unsigned(...)` was lowered as i64, while the overloaded GPR helpers
// used the source-level `gpr_idx` range type. The width mismatch made
// `v(reg) = rhs` miss the setter alternative and fall back to a getter-
// shaped call, so `MOV r, imm` became a no-op.

default Order dec

$include <prelude.sail>
type gpr_idx = range(0, 15)

register GPR : vector(16, bits(64))

val read_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = match os {
  16 => GPR[idx][15..0],
  32 => GPR[idx][31..0],
  64 => GPR[idx]
}

val write_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) = match os {
  16 => GPR[idx] = GPR[idx][63..16] @ v,
  32 => GPR[idx] = zero_extend(v),
  64 => GPR[idx] = v
}

overload v = {read_gpr, write_gpr}

function mov_imm_like(os, op) = {
  let reg = unsigned(op);
  match os {
    16 => v(reg) = 0x1234,
    32 => v(reg) = 0x89abcdef,
    64 => v(reg) = 0x123456789abcdef0
  };
  print_int(unsigned(v(os, reg)))
}

val main : unit -> unit

function main() = {
  mov_imm_like(16, 0b001);
  mov_imm_like(32, 0b010);
  mov_imm_like(64, 0b011)
}

// EXPECT:
// 4660
// 2309737967
// 1311768467463790320
