// Runtime-offset bitvector slice assignment on a mutable local.
// The read side already handles slices whose width is statically known
// even when the low/high bounds are expressions like `(lo + 63)..lo`.
// The write side used to silently drop the assignment unless both
// bounds were integer literals, so loops like sail-x86's avx_unpcklpd
// accumulated all-zero results.

default Order dec

$include <prelude.sail>
function pack_two(a : bits(64), b : bits(64)) -> bits(128) = {
  var r : bits(128) = zeros();
  foreach (i from 0 to 1) {
    let lo = i * 64;
    let v = if i == 0 then a else b;
    r[(lo + 63)..lo] = v
  };
  r
}

val main : unit -> unit

function main() = {
  let r : bits(128) = pack_two(0x1122334455667788, 0x99aabbccddeeff00);
  print_int(unsigned(r[63..0]));
  print_int(unsigned(r[127..64]))
}

// EXPECT:
// 1234605616436508552
// -7373874951294615808
