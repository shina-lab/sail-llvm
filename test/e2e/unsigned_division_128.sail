// Full-width unsigned integer views must keep unsigned division and ordering.
default Order dec
$include <prelude.sail>

overload operator / = {tdiv_int}
overload operator % = {_tmod_int}

val divide : (bool, bits(128), bits(64)) -> unit
function divide(use_wide, n, d) = {
  let dividend = if use_wide then unsigned(n) else unsigned(0x0000000000000008);
  let divisor = unsigned(d);
  let quotient = dividend / divisor;
  let remainder = dividend % divisor;
  print_bits(get_slice_int(128, quotient, 0));
  print_bits(get_slice_int(64, remainder, 0));
  print_int(if quotient >= pow2(64) then 1 else 0)
}

val main : unit -> unit
function main() = {
  divide(true, 0xafe1f3ed928c2ab108d23fba8f3254e1, 0xb0a526350a0b27ea);
  divide(true, 0xffffffffffffffffffffffffffffffff, 0x0000000000000001);
  divide(false, 0xffffffffffffffffffffffffffffffff, 0x0000000000000003);
  print_int(if -1 < unsigned(0x0000000000000001) then 1 else 0);
  print_int(tdiv_int(-7, 3));
  print_int(tmod_int(-7, 3))
}

// EXPECT:
// 0x0000000000000000FEE51D66FC2D6163
// 0x13FB37ED16A03B63
// 0
// 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF
// 0x0000000000000000
// 1
// 0x00000000000000000000000000000002
// 0x0000000000000002
// 0
// 1
// -2
// -1
