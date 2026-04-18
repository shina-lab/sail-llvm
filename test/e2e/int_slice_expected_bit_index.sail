// Regression test: slicing an `int` must extract the requested bit range,
// not just truncate the low bits.
//
// Current bad lowering turns:
//   selector[2]      into trunc b1(selector)
//   selector[15..3]  into trunc b13(selector)
//
// That is equivalent to reading bit 0 and bits 12:0 instead of the
// requested slice, which corrupts selector decoding in the x86 model.

default Order dec

$include <prelude.sail>

function probe(selector : int) -> unit = {
  let ti : bit = selector[2];
  let index : bits(13) = selector[15..3];
  print_bits(zero_extend(ti));
  print_bits(zero_extend(index @ 0b000))
}

function main() -> unit = {
  probe(4);
  probe(1);
  probe(40)
}

// EXPECT:
// 0x0000000000000001
// 0x0000000000000000
// 0x0000000000000000
// 0x0000000000000000
// 0x0000000000000000
// 0x0000000000000028
