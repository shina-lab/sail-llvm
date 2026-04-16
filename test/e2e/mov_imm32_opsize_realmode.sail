// Regression from sail-x86 reset code: in real mode, the operand-size
// prefixed instruction
//   66 BC 00 70 00 00    mov esp, 0x7000
// should consume 6 bytes and zero-extend the 32-bit immediate into RSP.
//
// Current sailc-built sail-x86 instead skips four extra bytes and leaves
// the stack pointer garbage. This reducer keeps only the relevant shape:
// scan the 0x66 prefix, decode opcode 0xBC, and execute the exact x86-model
// handler shape:
//   let reg = unsigned(...);
//   let os = opsize(pfx);
//   v(reg) = fetch(os / 8)

default Order dec

$include <prelude.sail>
type byte = bits(8)
type word = bits(16)
type dword = bits(32)
type qword = bits(64)
type gpr_idx = range(0, 7)

let RSP : gpr_idx = 4

struct Prefixes = {
  has_opsize : bool,
}

val default_prefixes : unit -> Prefixes
function default_prefixes() = struct { has_opsize = false }

register buf : vector(16, byte)
register decode_pos : int = 0
register GPR : vector(8, dec, qword) = [
  0x1111111111111111,
  0x2222222222222222,
  0x3333333333333333,
  0x4444444444444444,
  0x5555555555555555,
  0x6666666666666666,
  0x7777777777777777,
  0x8888888888888888
]

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  let r : bits(8 * 'n) = match n {
    1 => zero_extend(buf[decode_pos]),
    2 => {
      let lo : word = zero_extend(buf[decode_pos]);
      let hi : word = zero_extend(buf[decode_pos + 1]);
      lo | (hi << 8)
    },
    4 => {
      let b0 : dword = zero_extend(buf[decode_pos]);
      let b1 : dword = zero_extend(buf[decode_pos + 1]);
      let b2 : dword = zero_extend(buf[decode_pos + 2]);
      let b3 : dword = zero_extend(buf[decode_pos + 3]);
      b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)
    },
    _ => sail_zeros(8 * n),
  };
  decode_pos = decode_pos + n;
  r
}

val scan_prefixes : unit -> (Prefixes, byte)
function scan_prefixes() = {
  var pfx : Prefixes = default_prefixes();
  var opcode : byte = 0x00;
  var done : bool = false;

  while ~(done) do {
    let b : byte = fetch(1);
    match unsigned(b) {
      102 => pfx = {pfx with has_opsize = true},
      _ => { opcode = b; done = true; }
    }
  };
  (pfx, opcode)
}

val opsize : Prefixes -> {16, 32, 64}
function opsize(pfx) = if pfx.has_opsize then 32 else 16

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

val exec_mov_oi : (byte, Prefixes) -> unit
function exec_mov_oi(opcode, pfx) = {
  let reg : gpr_idx = unsigned(opcode[2..0]);
  let os = opsize(pfx);
  v(reg) = fetch(os / 8)
}

val main : unit -> unit

function main() = {
  // 66 BC 00 70 00 00 66 BA ...
  buf[0] = 0x66; buf[1] = 0xBC;
  buf[2] = 0x00; buf[3] = 0x70; buf[4] = 0x00; buf[5] = 0x00;
  buf[6] = 0x66; buf[7] = 0xBA;

  let (pfx, opcode) = scan_prefixes();
  exec_mov_oi(opcode, pfx);

  print_int(decode_pos);
  print_int(unsigned(GPR[RSP]))
}

// EXPECT:
// 6
// 28672
