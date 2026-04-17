// `sail_mask(len, v)` - upstream prelude helper: truncate to `len`
// if v is wider, else zero-extend. Equivalent to
// `if len <= length(v) then truncate(v, len) else sail_zero_extend(v, len)`.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Widen from bits(8) to bits(16).
  print_bits(sail_mask(16, 0xAB : bits(8)));   // 0x00AB
  // Truncate from bits(16) to bits(8).
  print_bits(sail_mask(8, 0xABCD : bits(16))); // 0xCD
  // Same width: identity.
  print_bits(sail_mask(4, 0xE : bits(4)))      // 0xE
}

// EXPECT:
// 0x00AB
// 0xCD
// 0xE
