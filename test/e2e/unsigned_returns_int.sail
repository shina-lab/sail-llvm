// Test that unsigned() returns FInt (sail int), not FBits.
// With i128 ints, unsigned(bits(N)) must return FInt(128) so overload
// resolution can distinguish int args from bits args by width.

default Order dec

$include <prelude.sail>
register R : vector(8, bits(64))

val write_reg : forall 'os, 'os in {16, 64}. (implicit('os), int, bits('os)) -> unit
function write_reg(os, idx, v) = match os {
  16 => R[idx] = R[idx][63..16] @ v,
  64 => R[idx] = v,
  _  => ()
}

overload v = {write_reg}

val main : unit -> unit

function main() -> unit = {
  R[7] = 0x0000000000000000;
  // unsigned(bits(4)) should produce FInt, not FBits(64)
  let reg = unsigned(0b0 @ 0b111);
  v(reg) = 0x3920 : bits(16);
  print_bits(R[7]);
}

// EXPECT:
// 0x0000000000003920
