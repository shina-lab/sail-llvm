default Order dec

$include <prelude.sail>

type gpr_idx = range(0, 3)
type mem_idx = range(0, 0)
type qword = bits(64)

union RM = {
  RM_reg : gpr_idx,
  RM_mem : mem_idx
}

register GPR : vector(4, dec, qword)
register MEM : vector(1, dec, qword)

val read_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) =
  if os == 16 then GPR[idx][15..0]
  else if os == 32 then GPR[idx][31..0]
  else GPR[idx]

val write_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) =
  if os == 16 then GPR[idx] = GPR[idx][63..16] @ v
  else if os == 32 then GPR[idx] = zero_extend(v)
  else GPR[idx] = v

val read_rm_val : forall 'os, 'os in {16, 32, 64}. (implicit('os), RM) -> bits('os)
function read_rm_val(os, rm) =
  match rm {
    RM_reg(r) => read_gpr(os, r),
    RM_mem(m) =>
      if os == 16 then MEM[m][15..0]
      else if os == 32 then MEM[m][31..0]
      else MEM[m]
  }

val write_rm_val : forall 'os, 'os in {16, 32, 64}. (implicit('os), RM, bits('os)) -> unit
function write_rm_val(os, rm, v) =
  match rm {
    RM_reg(r) => write_gpr(os, r, v),
    RM_mem(m) =>
      if os == 16 then MEM[m] = MEM[m][63..16] @ v
      else if os == 32 then MEM[m] = MEM[m][63..32] @ v
      else MEM[m] = v
  }

overload v = {read_gpr, write_gpr, read_rm_val, write_rm_val}

val choose_size : int -> {16, 32, 64}
function choose_size(mode) = match mode {
  0 => 16,
  1 => 32,
  _ => 64,
}

val reset_state : unit -> unit
function reset_state() = {
  GPR[0] = 0x1111111111111111;
  GPR[1] = 0x2222222233330003;
  GPR[2] = 0x4444444455556666;
  GPR[3] = 0x7777777788889999;
  MEM[0] = 0xAAAABBBBCCCC0005
}

val xadd_like : int -> unit
function xadd_like(mode) = {
  reset_state();
  let os = choose_size(mode);
  let reg : gpr_idx = 1;
  let dest : RM = RM_mem(0);
  let mem_val = v(os, dest);
  let reg_val = v(os, reg);
  let sum = mem_val + reg_val;
  v(reg) = mem_val;
  v(os, dest) = sum;
  print_bits(MEM[0]);
  print_bits(GPR[1])
}

val main : unit -> unit
function main() = {
  xadd_like(0);
  xadd_like(1);
  xadd_like(2)
}

// EXPECT:
// 0xAAAABBBBCCCC0008
// 0x2222222233330005
// 0xAAAABBBBFFFF0008
// 0x00000000CCCC0005
// 0xCCCCDDDDFFFF0008
// 0xAAAABBBBCCCC0005
