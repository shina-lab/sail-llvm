// Named bitvector arithmetic / comparison builtins. The prelude
// declares `add_bits`, `sub_bits`, `and_bits`, `or_bits`, `xor_bits`
// (all infix `+`, `-`, `&`, `|`, `^` on bits) plus `eq_bits`,
// `neq_bits`, `lt_bits`, `lteq_bits`, `gt_bits`, `gteq_bits`. Sema
// lists every one of these as a known builtin.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Arithmetic.
  print_bits(add_bits(0x0f, 0x03));     // 0x12
  print_bits(sub_bits(0x20, 0x03));     // 0x1D
  print_bits(and_bits(0xff, 0x0f));     // 0x0F
  print_bits(or_bits(0xa0, 0x05));      // 0xA5
  print_bits(xor_bits(0xff, 0xaa));     // 0x55

  // Comparisons (unsigned on bits).
  print_int(if eq_bits(0x10, 0x10) then 1 else 0);   // 1
  print_int(if neq_bits(0x10, 0x11) then 1 else 0);  // 1
  print_int(if lt_bits(0x10, 0x11) then 1 else 0);   // 1
  print_int(if lteq_bits(0x10, 0x10) then 1 else 0); // 1
  print_int(if gt_bits(0x11, 0x10) then 1 else 0);   // 1
  print_int(if gteq_bits(0x10, 0x10) then 1 else 0)  // 1
}

// EXPECT:
// 0x12
// 0x1D
// 0x0F
// 0xA5
// 0x55
// 1
// 1
// 1
// 1
// 1
// 1
