// Repro for the case-split-on-bounded-set Form 1 wider-arm bug:
//
//   let imm : qword = sign_extend(fetch(if os == 16 then 2 else 4));
//
// The Form 1 rewrite distributes the call over the if-then-else,
// but it sized the join slot from the THEN-branch type — bits(16)
// for `fetch(2)` — and coerced the ELSE-branch's bits(32) value
// for `fetch(4)` down to bits(16), losing the high half.
//
// Concrete consequence: in 32-bit protected mode, `or eax,
// 0x80000000` lowered as `or eax, 0x00000000` (the imm32 was
// truncated to imm16=0), and `mov cr0` never set the PG bit, so
// long-mode entry stalled.
//
// The fix lowers the larger-literal arm first so the slot is
// sized to the wider type, and the narrower arm gets coerced UP
// (zext) instead of down.

default Order dec

$include <prelude.sail>
val ones_n : forall 'n. int('n) -> bits(8 * 'n)
function ones_n(n) = sail_ones(n * 8)

function pick(big : bool) -> int = {
  // The if-then-else feeds an int literal (2 vs 4) into a
  // polymorphic-width call. Without the wider-arm fix, the
  // join slot is sized for `ones_n(2)` (bits(16) = 0xFFFF)
  // and `ones_n(4)`'s bits(32) (= 0xFFFFFFFF) gets truncated
  // to 0xFFFF.
  let v : bits(64) = zero_extend(ones_n(if big then 4 else 2));
  unsigned(v)
}

val main : unit -> unit

function main() = {
  print_int(pick(false));   // ones_n(2)  -> 0xFFFF       = 65535
  print_int(pick(true))     // ones_n(4)  -> 0xFFFFFFFF   = 4294967295
}

// EXPECT:
// 65535
// 4294967295
