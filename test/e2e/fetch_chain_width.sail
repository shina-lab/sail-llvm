default Order dec

$include <prelude.sail>

val zeros : forall 'n, 'n >= 0. implicit('n) -> bits('n)
function zeros(n) = sail_zeros(n)

val sign_extend : forall 'n 'm, 'm >= 'n. (implicit('m), bits('n)) -> bits('m)
function sign_extend(m, v) = sail_sign_extend(v, m)

val quot_positive_round_zero = pure {interpreter: "quot_round_zero", lem: "hardware_quot", c: "tdiv_int", cpp: "tdiv_int"}
  : forall 'n 'm, 'n >= 0 & 'm > 0. (int('n), int('m)) -> int(div('n, 'm))
overload operator / = {quot_positive_round_zero}
overload ~ = {not_bool}

type byte = bits(8)
type word = bits(16)
type dword = bits(32)
type qword = bits(64)

enum PTAccess = { PT_Read, PT_Write, PT_Execute }
enum ProcessorMode = { RealMode, ProtectedMode, CompatibilityMode, LongMode }

type segreg_idx = range(0, 5)
let ES : segreg_idx = 0
let CS : segreg_idx = 1
let SS : segreg_idx = 2
let DS : segreg_idx = 3
let FS : segreg_idx = 4
let GS : segreg_idx = 5

struct SegDescCache = {
  seg_base    : qword,
  seg_limit   : dword,
  seg_type    : bits(4),
  seg_s       : bit,
  seg_dpl     : range(0, 3),
  seg_present : bit,
  seg_db      : bit,
  seg_l       : bit,
  seg_g       : bit,
}

struct Prefixes = {
  has_lock : bool,
  has_repne : bool,
  has_rep : bool,
  has_opsize : bool,
  has_adsize : bit,
  rex_w : bool,
  rex_r : bit,
  rex_x : bit,
  rex_b : bit,
  has_rex : bool,
}

union exception = { Fault : int }

register RIP : qword
register decode_pos : qword
register insn_start : qword
register next_rip : option(qword) = None()
register cur_mode : ProcessorMode = RealMode
register SegCache : vector(6, SegDescCache)
register MEM : vector(1024, bits(8))

val default_seg_desc_cache : unit -> SegDescCache
function default_seg_desc_cache() = struct {
  seg_base = 0x0000000000000000,
  seg_limit = 0x0000FFFF,
  seg_type = 0b0011,
  seg_s = 0b1,
  seg_dpl = 0,
  seg_present = 0b1,
  seg_db = 0b0,
  seg_l = 0b0,
  seg_g = 0b0,
}

val default_prefixes : unit -> Prefixes
function default_prefixes() = struct {
  has_lock = false,
  has_repne = false,
  has_rep = false,
  has_opsize = false,
  has_adsize = 0b0,
  rex_w = false,
  rex_r = 0b0,
  rex_x = 0b0,
  rex_b = 0b0,
  has_rex = false,
}

val get_seg_base : segreg_idx -> qword
function get_seg_base(idx) = SegCache[idx].seg_base

val __read_mem : forall 'n, 'n > 0. (qword, int('n)) -> bits('n)
function __read_mem(addr, n) = match n {
  1 => 0b1,
  8 => {
    let i = unsigned(addr);
    assert(i < 1024);
    MEM[i]
  },
  16 => {
    let i = unsigned(addr);
    assert(i < 1023);
    MEM[i + 1] @ MEM[i]
  },
  _ => zeros()
}

val phys_read : forall 'n, 'n > 0. (implicit('n), qword) -> bits('n)
function phys_read(n, addr) = __read_mem(addr, n)

val __mem_read_crossing : forall 'n, 'n > 0. (qword, int('n), PTAccess) -> bits('n)
function __mem_read_crossing(addr, n, access) = zeros()

val translate_addr : (qword, PTAccess) -> qword
function translate_addr(addr, access) = addr

val read_mem_linear : forall 'n, 'n > 0. (implicit('n), qword, PTAccess) -> bits('n)
function read_mem_linear(n, addr, access) = {
  let page_offset = unsigned(addr & 0x0000000000000FFF);
  if page_offset + n / 8 <= 4096 then {
    let paddr = translate_addr(addr, access);
    phys_read(n, paddr)
  } else {
    __mem_read_crossing(addr, n, access)
  }
}

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  if unsigned(decode_pos) - unsigned(insn_start) + n > 15 then {
    throw(Fault(0))
  };
  let addr = decode_pos + get_seg_base(CS);
  let result : bits(8 * 'n) = read_mem_linear(addr, PT_Execute);
  decode_pos = decode_pos + n;
  result
}

val scan_prefixes : unit -> (Prefixes, byte)
function scan_prefixes() = {
  var pfx : Prefixes = default_prefixes();
  var opcode : byte = 0x00;
  var done : bool = false;
  while ~(done) do {
    let b : byte = fetch(1);
    let bv : range(0, 255) = unsigned(b);
    match bv {
      _ => { opcode = b; done = true; }
    }
  };
  (pfx, opcode)
}

val decode_execute : unit -> unit
function decode_execute() = {
  let (pfx, opcode) = scan_prefixes();
  let op : range(0, 255) = unsigned(opcode);
  match op {
    235 => {
      let imm : byte = fetch(1);
      next_rip = Some(decode_pos + sign_extend(imm))
    },
    _ => (),
  }
}

val main : unit -> unit

function main() -> unit = {
  foreach (i from 0 to 5) {
    SegCache[i] = default_seg_desc_cache()
  };
  SegCache[CS].seg_base = 0x0000000000000200;
  MEM[512] = 0xEB;
  MEM[513] = 0x6A;
  RIP = 0x0000000000000000;
  decode_pos = 0x0000000000000000;
  insn_start = 0x0000000000000000;
  try {
    decode_execute();
    match next_rip {
      Some(x) => print_bits(x[15..0]),
      None() => print_bits(0x0000)
    }
  } catch {
    Fault(_) => print_bits(0xFFFF)
  }
}

// EXPECT:
// 0x006C
