// Test that integer multiplication correctly produces both the
// low 64-bit wrapped result and the full 128-bit product.
//
// Regression: unconditional i128 Mul widening changed 64-bit
// overflow semantics, causing extra bits to leak through shifts
// in native_sched_clock's mul_u64_u32_shr pattern.

default Order dec

function main() -> unit = {
  let a : bits(64) = 0xFFFFFFFFFFFFFFFF;
  let b : bits(64) = 0x0000000000000003;
  let product : int = unsigned(a) * unsigned(b);

  // Low 64 bits: 0xFFFFFFFFFFFFFFFD
  let lo : bits(64) = to_bits(64, product);
  print_int(unsigned(lo[31..0]));   // 0xFFFFFFFD = 4294967293

  // Full 128-bit product: 0x2_FFFFFFFFFFFFFFFD
  let full : bits(128) = to_bits(128, product);
  print_int(unsigned(full[127..64]));  // 2
  print_int(unsigned(full[31..0]))     // 0xFFFFFFFD = 4294967293
}

// EXPECT:
// 4294967293
// 2
// 4294967293
