// Regression from sail-x86 DOS boot: the instruction-stream fetch path
// `fetch(4)` goes through `read_mem_linear` and `phys_read`.
// The fetched 32-bit immediate must survive that polymorphic path and
// zero-extend correctly through the bounded-width setter path `v(reg) = fetch(os / 8)`.

default Order dec

$include <prelude.sail>

type byte = bits(8)
type dword = bits(32)
type qword = bits(64)
type gpr_idx = range(0, 15)

enum PTAccess = { PT_Read, PT_Write, PT_Execute }

let RBX : gpr_idx = 3
let RSI : gpr_idx = 6

register mem : vector(16, byte)
register decode_pos : qword = 0
register GPR : vector(16, qword) = [
  0x1111111111111111, 0x2222222222222222,
  0x3333333333333333, 0x4444444444444444,
  0x5555555555555555, 0x6666666666666666,
  0x7777777777777777, 0x8888888888888888,
  0x9999999999999999, 0xAAAAAAAAAAAAAAAA,
  0xBBBBBBBBBBBBBBBB, 0xCCCCCCCCCCCCCCCC,
  0xDDDDDDDDDDDDDDDD, 0xEEEEEEEEEEEEEEEE,
  0xFFFFFFFFFFFFFFFF, 0x0123456789ABCDEF
]

val phys_read : forall 'n, 'n > 0. (implicit('n), qword) -> bits('n)
function phys_read(n, addr) = match n {
  8 => zero_extend(mem[unsigned(addr)]),
  32 => {
    let b0 : dword = zero_extend(mem[unsigned(addr)]);
    let b1 : dword = zero_extend(mem[unsigned(addr) + 1]);
    let b2 : dword = zero_extend(mem[unsigned(addr) + 2]);
    let b3 : dword = zero_extend(mem[unsigned(addr) + 3]);
    b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)
  },
  _ => sail_zeros(n),
}

val read_mem_linear : forall 'n, 'n > 0. (implicit('n), qword, PTAccess) -> bits('n)
function read_mem_linear(n, addr, access) = phys_read(n, addr)

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  let result : bits(8 * 'n) = read_mem_linear(decode_pos, PT_Execute);
  decode_pos = decode_pos + n;
  result
}

val write_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) = match os {
  8 => GPR[idx] = GPR[idx][63..8] @ v,
  16 => GPR[idx] = GPR[idx][63..16] @ v,
  32 => GPR[idx] = zero_extend(v),
  64 => GPR[idx] = v
}

val read_gpr : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = match os {
  8 => GPR[idx][7..0],
  16 => GPR[idx][15..0],
  32 => GPR[idx][31..0],
  64 => GPR[idx]
}

overload v = {read_gpr, write_gpr}

val store_fetch : ({16, 32, 64}, gpr_idx) -> unit
function store_fetch(os, reg) = {
  v(reg) = fetch(os / 8)
}

val main : unit -> unit

function main() = {
  mem[0] = 0xf8; mem[1] = 0x0c; mem[2] = 0x00; mem[3] = 0x00;
  mem[4] = 0xfc; mem[5] = 0x0c; mem[6] = 0x00; mem[7] = 0x00;
  store_fetch(32, RBX);
  store_fetch(32, RSI);
  print_endline(hex_str(unsigned(GPR[RBX])));
  print_endline(hex_str(unsigned(GPR[RSI])))
}

// EXPECT:
// 0xcf8
// 0xcfc
