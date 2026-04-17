// `truncate` / `sail_truncate` / `truncate_lsb` / `sail_truncate_lsb`
// — reduce a bitvector to a narrower width. `truncate` drops the
// high bits (keeps low); `truncate_lsb` drops the low bits (keeps
// high). Sema lists all four as known builtins.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(16) = 0xABCD;
  print_bits(truncate(x, 8));       // 0xCD (low byte)
  print_bits(truncate_lsb(x, 8));   // 0xAB (high byte)
  print_bits(truncate(x, 4));       // 0xD
  print_bits(truncate_lsb(x, 4))    // 0xA
}

// EXPECT:
// 0xCD
// 0xAB
// 0xD
// 0xA
