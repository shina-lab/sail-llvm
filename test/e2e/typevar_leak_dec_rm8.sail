default Order dec

$include <prelude.sail>
type qword = bits(64)
type gpr_idx = range(0, 15)

struct GPRRef = { gpr_idx : gpr_idx, has_rex : bool }
struct MemRef = { addr : qword }
union RM = { RM_reg : GPRRef, RM_mem : MemRef }

val __read_mem : forall 'n, 'n > 0. (qword, int('n)) -> bits('n)
val __write_mem : forall 'n, 'n > 0. (qword, int('n), bits('n)) -> unit

register GPR : vector(16, dec, bits(64)) = [
  0x1122334455667788, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0
]

val read_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, r) = GPR[r][os - 1 .. 0]

val write_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, r, x) = GPR[r][os - 1 .. 0] = x

val read_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef) -> bits('os)
function read_gpr_ref(os, r) = read_gpr(r.gpr_idx)

val write_gpr_ref : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), GPRRef, bits('os)) -> unit
function write_gpr_ref(os, r, x) = write_gpr(r.gpr_idx, x)

val phys_read : forall 'n, 'n > 0. (implicit('n), qword) -> bits('n)
function phys_read(n, addr) = __read_mem(addr, n)

val phys_write : forall 'n, 'n > 0. (implicit('n), qword, bits('n)) -> unit
function phys_write(n, addr, data) = __write_mem(addr, n, data)

val read_mem_linear : forall 'n, 'n > 0. (implicit('n), qword) -> bits('n)
function read_mem_linear(n, addr) = phys_read(addr)

val write_mem_linear : forall 'n, 'n > 0. (implicit('n), qword, bits('n)) -> unit
function write_mem_linear(n, addr, data) = phys_write(addr, data)

val read_mem_ref : forall 'n, 'n > 0. (implicit('n), MemRef) -> bits('n)
function read_mem_ref(n, m) = read_mem_linear(m.addr)

val write_mem_ref : forall 'n, 'n > 0. (implicit('n), MemRef, bits('n)) -> unit
function write_mem_ref(n, m, data) = write_mem_linear(m.addr, data)

val read_rm_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), RM) -> bits('os)
function read_rm_val(os, rm) =
  match rm {
    RM_reg(r) => read_gpr_ref(r),
    RM_mem(m) => read_mem_ref(m),
  }

val write_rm_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), RM, bits('os)) -> unit
function write_rm_val(os, rm, x) =
  match rm {
    RM_reg(r) => write_gpr_ref(r, x),
    RM_mem(m) => write_mem_ref(m, x),
  }

val read_memref_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), MemRef) -> bits('os)
function read_memref_val(os, m) = read_mem_ref(m)

val write_memref_val : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), MemRef, bits('os)) -> unit
function write_memref_val(os, m, x) = write_mem_ref(m, x)

overload v = {read_gpr, write_gpr,
              read_gpr_ref, write_gpr_ref,
              read_memref_val, write_memref_val,
              read_rm_val, write_rm_val}

val update_flags_sub_no_cf : forall 'n, 'n >= 8. (bits('n), bits('n), bits('n)) -> unit
function update_flags_sub_no_cf(result, a, b) = ()

val exec_dec : forall 'os, 'os in {8, 16, 32, 64}. (bits('os)) -> bits('os)
function exec_dec(a) = {
  update_flags_sub_no_cf(a - 1, a, zero_extend(0b1));
  a - 1
}

function outer forall 'os, 'os in {8, 16, 32, 64}. (os : int('os), dest : RM) -> unit = {
  let _ = os;
  v(dest) = exec_dec(v(8, dest))
}

val main : unit -> unit

function main() = {
  __write_mem(0x1000, 64, 0x0000000000010001);
  __write_mem(0x1008, 16, 0xda60);
  outer(64, RM_mem(struct { addr = 0x1002 }));
  print_int(unsigned(__read_mem(0x1002, 8)));
  print_int(unsigned(__read_mem(0x1008, 8)));
  print_int(unsigned(__read_mem(0x1009, 8)))
}

// EXPECT:
// 0
// 96
// 218
