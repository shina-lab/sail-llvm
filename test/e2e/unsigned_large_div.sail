// Test that unsigned(bits(64)) produces correct non-negative values
// for large bitvectors, and that division of those values works.
//
// Sail's `unsigned` converts bits('n) to a non-negative `int`.
// For bits(64) with the high bit set, the result should be >= 2^63.
// With a signed 64-bit runtime integer, this wraps to negative,
// breaking division and comparison.

default Order dec

function main() -> unit = {
  // 0xFFFFFFFFFFFFFFFF unsigned = 2^64 - 1
  let x : bits(64) = 0xFFFFFFFFFFFFFFFF;
  let ux : int = unsigned(x);

  // ux / 1000 should be a large positive number
  // 2^64 - 1 = 18446744073709551615
  // 18446744073709551615 / 1000 = 18446744073709551 (truncated)
  // But with signed i64, ux = -1, and -1 / 1000 = 0 (wrong!)
  let q = ux / 1000;

  // Check: q must be positive (non-zero)
  // With correct unsigned semantics: q = 18446744073709551
  // With broken signed i64: q = 0
  if q > 0 then print_int(1) else print_int(0);

  // Also check: unsigned of a value with bit 63 set
  let y : bits(64) = 0x8000000000000000;
  let uy : int = unsigned(y);
  // uy should be 2^63 = 9223372036854775808
  // uy > 0 should be true
  if uy > 0 then print_int(1) else print_int(0);

  // Check comparison: uy >= pow2(63) should be true
  // (2^63 >= 2^63 is true)
  if uy >= pow2(63) then print_int(1) else print_int(0)
}

// EXPECT:
// 1
// 1
// 1
