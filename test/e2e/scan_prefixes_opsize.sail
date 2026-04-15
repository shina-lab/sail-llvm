// Reproduction of the scan_prefixes pattern from sail-x86.
// Tests that has_opsize is correctly set when the 66 prefix is scanned.
// Regression: struct update in match arm 102 failed to preserve
// has_opsize=true, causing opsize() to return 32 instead of 16.

default Order dec

$include <prelude.sail>
type segreg_idx = range(0, 5)
let ES : segreg_idx = 0
let CS : segreg_idx = 1
let SS : segreg_idx = 2
let DS : segreg_idx = 3
let FS : segreg_idx = 4
let GS : segreg_idx = 5

type simd_idx = range(0, 31)
type kreg_idx = range(0, 7)

enum Mode = { RealMode, ProtectedMode, CompatMode, LongMode }
register cur_mode : Mode

struct Prefixes = {
  has_lock : bool,
  has_repne : bool,
  has_rep : bool,
  seg_override : option(segreg_idx),
  has_opsize : bool,
  has_adsize : bit,
  rex_w : bool,
  rex_r : bit,
  rex_x : bit,
  rex_b : bit,
  has_rex : bool,
  vex_present : bool,
  vex_l : bool,
  vex_vvvv : simd_idx,
  vex_w : bool,
  evex_present : bool,
  evex_ll : range(0, 3),
  evex_vvvvv : simd_idx,
  evex_aaa : kreg_idx,
  evex_z : bit,
  evex_b : bool,
  evex_rr : bit,
}

val default_prefixes : unit -> Prefixes
function default_prefixes() = struct {
  has_lock = false, has_repne = false, has_rep = false,
  seg_override = None(),
  has_opsize = false, has_adsize = 0b0,
  rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0,
  has_rex = false,
  vex_present = false, vex_l = false, vex_vvvv = 0, vex_w = false,
  evex_present = false, evex_ll = 0, evex_vvvvv = 0,
  evex_aaa = 0, evex_z = 0b0, evex_b = false, evex_rr = 0b0,
}

register buf : vector(16, bits(8))
register decode_pos : int

union exception = { Fault : (int, int) }

val fetch1 : unit -> bits(8)
function fetch1() = {
  if decode_pos >= 15 then throw(Fault(13, 0));
  let b = buf[decode_pos];
  decode_pos = decode_pos + 1;
  b
}

val scan_prefixes : unit -> (Prefixes, bits(8))
function scan_prefixes() = {
  var pfx : Prefixes = default_prefixes();
  var opcode : bits(8) = 0x00;
  var done : bool = false;

  while ~(done) do {
    let b : bits(8) = fetch1();
    let bv : range(0, 255) = unsigned(b);

    match bv {
      240 => pfx = {pfx with has_lock = true, has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      242 => pfx = {pfx with has_repne = true, has_rep = false, has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      243 => pfx = {pfx with has_rep = true, has_repne = false, has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      38 => pfx = {pfx with seg_override = Some(ES), has_rex = false,
              rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      46 => pfx = {pfx with seg_override = Some(CS), has_rex = false,
              rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      54 => pfx = {pfx with seg_override = Some(SS), has_rex = false,
              rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      62 => pfx = {pfx with seg_override = Some(DS), has_rex = false,
              rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      100 => pfx = {pfx with seg_override = Some(FS), has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      101 => pfx = {pfx with seg_override = Some(GS), has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      102 => pfx = {pfx with has_opsize = true, has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      103 => pfx = {pfx with has_adsize = 0b1, has_rex = false,
               rex_w = false, rex_r = 0b0, rex_x = 0b0, rex_b = 0b0},
      bv if 64 <= bv & bv <= 79 & cur_mode == LongMode =>
        pfx = {pfx with
          has_rex = true,
          rex_w = b[3] == 0b1,
          rex_r = b[2],
          rex_x = b[1],
          rex_b = b[0],
        },
      _ => {
        opcode = b;
        done = true;
      },
    }
  };
  (pfx, opcode)
}

val opsize : Prefixes -> {16, 32, 64}
function opsize(pfx) =
  if pfx.rex_w then 64
  else if cur_mode == LongMode then {
    if pfx.has_opsize then 16 else 32
  } else {
    if pfx.has_opsize then 32 else 16
  }

val do_test : unit -> unit
function do_test() = {
  // Test 1: 66 C7 (movw with opsize prefix)
  buf[0] = 0x66; buf[1] = 0xC7;
  decode_pos = 0;
  let (pfx1, op1) = scan_prefixes();
  let os1 = opsize(pfx1);
  if pfx1.has_opsize then print_int(1) else print_int(0);  // must be 1
  print_int(os1);                                           // must be 16
  print_int(unsigned(op1));                                 // must be 199 (0xC7)

  // Test 2: plain C7 (no prefix)
  buf[0] = 0xC7;
  decode_pos = 0;
  let (pfx2, op2) = scan_prefixes();
  let os2 = opsize(pfx2);
  if pfx2.has_opsize then print_int(1) else print_int(0);  // must be 0
  print_int(os2)                                            // must be 32
}

val main : unit -> unit

function main() -> unit = {
  cur_mode = LongMode;
  try {
    do_test()
  } catch {
    Fault(_, _) => print_int(999),
  }
}

// EXPECT:
// 1
// 16
// 199
// 0
// 32
