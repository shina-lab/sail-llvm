default Order dec
$include <prelude.sail>
$include <smt.sail>

// One operand can retain an unsigned view while the other is a signed int.
val check : (bits(128), int) -> unit
function check(bits_value, s) = {
  let u = unsigned(bits_value);
  print_int(if u < s then 1 else 0);
  print_int(if u <= s then 1 else 0);
  print_int(if u > s then 1 else 0);
  print_int(if u >= s then 1 else 0);
  print_int(if s < u then 1 else 0);
  print_int(if s <= u then 1 else 0);
  print_int(if s > u then 1 else 0);
  print_int(if s >= u then 1 else 0);
  print_int(if u == s then 1 else 0);
  print_int(if u != s then 1 else 0);
  print_bits(get_slice_int(128, tdiv_int(u, s), 0));
  print_int(tmod_int(u, s));
  print_int(tdiv_int(s, u));
  print_int(tmod_int(s, u));
  print_bits(get_slice_int(128, ediv_int(u, s), 0));
  print_int(emod_int(u, s));
  print_int(ediv_int(s, u));
  let r = emod_int(s, u);
  print_bits(get_slice_int(128, r, 0));
  print_int(if r >= pow2(64) then 1 else 0)
}

val main : unit -> unit
function main() = {
  check(0xfffffffffffffffffffffffffffffffd, -3);
  check(0xfffffffffffffffffffffffffffffffd, 3)
}

// EXPECT:
// 0
// 0
// 1
// 1
// 1
// 1
// 0
// 0
// 0
// 1
// 0xAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC
// 1
// 0
// -3
// 0xAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC
// 1
// -1
// 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFA
// 1
// 0
// 0
// 1
// 1
// 1
// 1
// 0
// 0
// 0
// 1
// 0x55555555555555555555555555555554
// 1
// 0
// 3
// 0x55555555555555555555555555555554
// 1
// 0
// 0x00000000000000000000000000000003
// 0
