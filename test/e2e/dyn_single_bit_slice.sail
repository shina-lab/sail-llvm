// Regression: `b[i..i]` with a non-constant `i` (a Var, not an
// IntLit) silently returned the entire bitvector instead of just
// bit `i`. The Index handler's dynamic-single-bit lowering only
// fired when idx_hi was absent (`b[i]`), so the explicit-range
// spelling fell through to the const-fold path, that path failed
// because the indices weren't constants, and the handler returned
// the whole value `v`. Caller-side coercion then truncated the
// 32-bit result to bits(1) — i.e. always bit 0.
//
// Fix: when idx_lo and idx_hi are both present and are the same
// Var, treat as the dynamic single-bit case (lshr+and+trunc) just
// like `b[i]`.

default Order dec

$include <prelude.sail>
function get_bit(b : bits(32), i : int) -> bits(1) = b[i..i]

val main : unit -> unit

function main() = {
  let b : bits(32) = 0x80000001;
  print_int(unsigned(get_bit(b, 0)));   // 1
  print_int(unsigned(get_bit(b, 31)));  // 1
  print_int(unsigned(get_bit(b, 15)));  // 0
  print_int(unsigned(get_bit(b, 7)))    // 0
}

// EXPECT:
// 1
// 1
// 0
// 0
