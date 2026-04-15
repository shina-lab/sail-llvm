// alu_compute returns (bits('os), bool) and the case-split-on-
// bounded-set rewrite was picking the first arm's tuple as the
// slot type, which truncated 16/32/64-bit ALU results down to 8.
// Mirrors the sail-x86 exec_alu_rm_reg shape.

default Order dec

$include <prelude.sail>
union Op = { Add : unit, Sub : unit }

val compute : forall 'os, 'os in {8, 16, 32, 64}.
  (Op, bits('os), bits('os), int('os)) -> (bits('os), bool)
function compute(op, a, b, _) =
  match op {
    Add() => (a + b, true),
    Sub() => (a - b, false),
  }

val do_alu : (Op, int, int, {8, 16, 32, 64}) -> int
function do_alu(op, a_in, b_in, os) = {
  let a : bits(64) = to_bits(64, a_in);
  let b : bits(64) = to_bits(64, b_in);
  let (result, wb) =
    match os {
      8  => { let (r, w) = compute(op, a[7..0],  b[7..0],  8);  (zero_extend(64, r), w) },
      16 => { let (r, w) = compute(op, a[15..0], b[15..0], 16); (zero_extend(64, r), w) },
      32 => { let (r, w) = compute(op, a[31..0], b[31..0], 32); (zero_extend(64, r), w) },
      64 => { let (r, w) = compute(op, a, b, 64);                (r, w) },
    };
  let _ = wb;
  unsigned(result)
}

val main : unit -> unit

function main() = {
  print_int(do_alu(Add(), 4660,  4608, 16));  // 0x2434 = 9268
  print_int(do_alu(Sub(), 22136, 4608, 16));  // 0x4478 = 17528
  print_int(do_alu(Add(), 255,   1,    8));   // 0x00 (wraps) = 0
  print_int(do_alu(Add(), 256,   254,  16))   // 0x1fe = 510
}

// EXPECT:
// 9268
// 17528
// 0
// 510
