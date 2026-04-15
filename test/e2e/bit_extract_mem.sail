// Tests bit extraction from a value read from a register/memory,
// not from a literal. The parse_seg_descriptor function reads two
// dwords from the GDT and extracts bits. If bit extraction on a
// runtime value is broken, the D bit (bit 22) would be wrong.

default Order dec

$include <prelude.sail>
register R : bits(32) = 0x00000000

function extract_bit22(v : bits(32)) -> bit = v[22]

val main : unit -> unit

function main() = {
  R = 0x00CF9B00;
  let v = R;
  let b22 = extract_bit22(v);
  print_int(unsigned(b22));  // expect 1

  // Also test via function call
  let b23 = v[23];
  print_int(unsigned(b23));  // expect 1 (G bit)

  let b21 = v[21];
  print_int(unsigned(b21));  // expect 0 (L bit)

  // Test with a different value where bit 22 is 0
  R = 0x00009B00;
  let v2 = R;
  let b22_2 = extract_bit22(v2);
  print_int(unsigned(b22_2))  // expect 0
}

// EXPECT:
// 1
// 1
// 0
// 0
