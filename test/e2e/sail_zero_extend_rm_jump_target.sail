// Regression from sail-x86 Linux boot: protected-mode `jmp eax`
// should jump to 0x00100000. The x86 model path is a bounded-width
// RM read followed by `sail_zero_extend(value, 64)`.
//
// A recent sailc regression in the generic finite-int call-site split
// picked the narrowest specialization first, allocated a b16 join
// slot, and truncated the 32-bit branch result before the final
// zero-extension.

default Order dec

$include <prelude.sail>
type qword = bits(64)
type gpr_idx = range(0, 15)

struct GPRRef = {
  gpr_idx : gpr_idx,
  has_rex : bool,
}

struct Prefixes = {
  has_opsize : bool,
  rex_w : bool,
}

union RM = {
  RM_reg : GPRRef
}

let RAX : gpr_idx = 0

register GPR : vector(16, qword)

val opsize_forced64 : Prefixes -> {16, 32, 64}
function opsize_forced64(pfx) =
  if pfx.rex_w then 64 else if pfx.has_opsize then 16 else 32

val read_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = match os {
  8 => GPR[idx][7..0],
  16 => GPR[idx][15..0],
  32 => GPR[idx][31..0],
  64 => GPR[idx]
}

val read_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef) -> bits('os)
function read_gpr_ref(os, r) = read_gpr(os, r.gpr_idx)

val read_rm_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), RM) -> bits('os)
function read_rm_val(os, rm) = match rm {
  RM_reg(r) => read_gpr_ref(os, r)
}

val main : unit -> unit

function main() = {
  GPR[0] = 0x0000000000100000;
  let pfx : Prefixes = struct { has_opsize = false, rex_w = false };
  let dest : RM = RM_reg(struct { gpr_idx = RAX, has_rex = false });
  let target : qword = sail_zero_extend(read_rm_val(opsize_forced64(pfx), dest), 64);
  print_endline(hex_str(unsigned(target)))
}

// EXPECT:
// 0x100000
