default Order dec
$include <prelude.sail>

overload operator / = {tdiv_int}

val unsigned_value : bits(128) -> int
function unsigned_value(x) = unsigned(x)

// Both match results and loop-carried mutable values preserve the unsigned
// view. Named division/remainder builtins have the same integer semantics.
val check : (bool, bits(128)) -> unit
function check(wide, bits_value) = {
  let n : int = match wide {
    true => unsigned_value(bits_value),
    false => 8
  };
  var value : int = n;
  foreach (i from 0 to 1) {
    value = tdiv_int(value, 1)
  };
  print_bits(get_slice_int(128, tdiv_int(value, 3), 0));
  print_bits(get_slice_int(128, tmod_int(value, unsigned(0x80000000000000000000000000000000)), 0));
  print_int(if value < 1 then 1 else 0);
  print_int(if value <= 1 then 1 else 0);
  print_int(if value > 1 then 1 else 0);
  print_int(if value >= 1 then 1 else 0);
  // A later signed assignment must not change earlier loads' interpretation.
  value = -7;
  print_int(value / 3);
  // A signed branch must not be classified as nonnegative.
  let s = if wide then -7 else 8;
  print_int(tdiv_int(s, 3));
  print_int(tmod_int(s, 3))
}

val main : unit -> unit
function main() = {
  check(true, 0xffffffffffffffffffffffffffffffff);
  check(false, 0xffffffffffffffffffffffffffffffff)
}

// EXPECT:
// 0x55555555555555555555555555555555
// 0x7FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF
// 0
// 0
// 1
// 1
// -2
// -2
// -1
// 0x00000000000000000000000000000002
// 0x00000000000000000000000000000008
// 0
// 0
// 1
// 1
// -2
// 2
// 2
