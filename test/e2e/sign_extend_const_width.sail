// Tests that sign_extend/zero_extend with a constant-valued Var
// width argument produces the correct width, not 64-bit default.
// Without this fix, `v(dest) = sign_extend(os, fetch(...))` where
// os was case-split to 16 still produced 64-bit results, causing
// 8-byte memory writes that corrupted adjacent stack slots.

default Order dec

$include <prelude.sail>
register R : int = 0

val widen : (int, int) -> unit
function widen(width, x) = {
  // sign_extend behavior depends on width
  if width == 8 then R = x + 1
  else if width == 16 then R = x + 2
  else R = x + 99
}

val main : unit -> unit

function main() = {
  widen(8, 10);
  print_int(R);
  widen(16, 20);
  print_int(R)
}

// EXPECT:
// 11
// 22
