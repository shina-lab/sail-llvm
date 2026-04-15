// Test that sign_extend on a bits(1) value from a tuple
// destructuring produces all-ones (for 1) or all-zeros (for 0).
//
// Mirrors x86 RDSEED: let (rnd, cf) = __rdseed64();
//                      v(r) = rnd & sign_extend(cf);

default Order dec

$include <prelude.sail>
register R : bits(64)

// Return a tuple of (data, flag) — mirrors __rdseed64 extern
val get_pair : unit -> (bits(64), bits(1))

function get_pair() -> (bits(64), bits(1)) = {
  (0xDEADBEEFCAFEBABE, 0b1)
}

val main : unit -> unit

function main() -> unit = {
  let (data, flag) = get_pair();

  // sign_extend(flag) should be all-ones since flag=1
  let mask : bits(64) = sign_extend(flag);
  R = mask;
  print_bits(R);

  // data & sign_extend(flag) should preserve data
  R = data & sign_extend(flag);
  print_bits(R);
}

// EXPECT:
// 0xFFFFFFFFFFFFFFFF
// 0xDEADBEEFCAFEBABE
