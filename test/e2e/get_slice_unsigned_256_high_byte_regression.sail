default Order dec

$include <prelude.sail>

function main() -> unit = {
  let a : bits(256) = 0xffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff;
  let b : bits(8) = get_slice_int(8, unsigned(a), 128);
  print_bits(b);
}

// EXPECT:
// 0xFF
