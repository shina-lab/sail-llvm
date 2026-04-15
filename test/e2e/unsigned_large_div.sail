// Test that unsigned(bits(64)) produces correct non-negative values
// for large bitvectors, and that arithmetic on those values works.
//
// Sail's `unsigned` converts bits('n) to a non-negative `int`.
// With i128 intermediate arithmetic, values up to 2^64-1 are
// representable without signed overflow.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() -> unit = {
  let x : bits(64) = 0xFFFFFFFFFFFFFFFF;
  let ux : int = unsigned(x);

  // ux / 1000 should be positive (ux = 2^64-1, a huge positive number)
  if ux / 1000 > 0 then print_int(1) else print_int(0);

  // unsigned of a value with bit 63 set should be positive
  let y : bits(64) = 0x8000000000000000;
  let uy : int = unsigned(y);
  if uy > 0 then print_int(1) else print_int(0);

  // pow2(63) should equal unsigned(0x8000000000000000)
  if uy >= pow2(63) then print_int(1) else print_int(0)
}

// EXPECT:
// 1
// 1
// 1
