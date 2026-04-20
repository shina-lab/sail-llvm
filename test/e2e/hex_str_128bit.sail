// sailc's `unsigned(bits(N))` for N > 64 with the high bit set returns
// a NEGATIVE int, which then prints as e.g. `-0xa7f8000` via hex_str
// instead of the correct positive two's-complement hex. Surfaced
// during sail-x86 IMUL debugging: logging
// `hex_str(unsigned(w))` for w : bits(128) printed a small negative
// number that looked like the raw product, hiding that the 128-bit
// representation was actually filled correctly.
//
// OCaml's C backend prints the full positive 128-bit hex.

default Order dec

$include <prelude.sail>

val main : unit -> unit

function main() = {
  // 128-bit value 0xFFFFFFFFFFFFFFFFFFFFFFFFFF5808000 (note the
  // extra `F` — high nibble all-ones). Equivalent to two's complement
  // of -0xA7F8000 at 128 bits.
  let w : bits(128) = 0xFFFFFFFFFFFFFFFFFFFFFFFFFF5808000;
  print_endline(hex_str(unsigned(w)))
}

// EXPECT:
// 0xfffffffffffffffffffffffff5808000
