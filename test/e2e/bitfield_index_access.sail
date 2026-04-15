// Regression: `c[mode]` (Sail's bracket-style bitfield accessor)
// fell through to the dynamic single-bit lowering at offset 0
// instead of slicing at the field's declared hi..lo range. The
// Index handler only checked for ExprKind::Field's bitfield path;
// when the index was a Var naming a bitfield field, the Var was
// lowered as an unknown local (defaults to const_int 0), so we
// emitted `lshr v, 0; and 1; trunc 1` — i.e. always bit 0.
//
// Fix: in the Index handler, when the LHS is FBits and the index is
// a bare Var that resolves to a registered bitfield field name,
// lower as a fixed slice at that field's hi..lo range — exactly
// what the Field path already does for the dotted accessor.

default Order dec

$include <prelude.sail>
bitfield ctrl : bits(8) = {
  enable  : 0,
  mode    : 2..1,
  rsvd    : 7..3
}

function get_mode_idx(c : ctrl) -> int = unsigned(c[mode])
function get_mode_dot(c : ctrl) -> int = unsigned(c.mode)
function get_rsvd_idx(c : ctrl) -> int = unsigned(c[rsvd])
function get_enable(c : ctrl)   -> int = unsigned(c[enable])

val main : unit -> unit

function main() = {
  let c : ctrl = Mk_ctrl(0b10101101);
  // bit 0 = 1
  // bits 2..1 = 0b10 = 2
  // bits 7..3 = 0b10101 = 21
  print_int(get_enable(c));    // 1
  print_int(get_mode_idx(c));  // 2
  print_int(get_mode_dot(c));  // 2 (already worked)
  print_int(get_rsvd_idx(c))   // 21
}

// EXPECT:
// 1
// 2
// 2
// 21
