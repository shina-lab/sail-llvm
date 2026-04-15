// Round-trip a 32-bit value through a Word struct of two
// bits(16) halves. \`combine\` concatenates them via the @
// operator; \`split\` builds the struct from extracted slices.

default Order dec

$include <prelude.sail>
struct Word = { hi : bits(16), lo : bits(16) }

function combine(w : Word) -> bits(32) = w.hi @ w.lo

function split(b : bits(32)) -> Word =
  struct { hi = b[31..16], lo = b[15..0] }

val main : unit -> unit

function main() = {
  let w = struct { hi = 0xdead : bits(16), lo = 0xbeef : bits(16) };
  print_bits(combine(w));
  let w2 = split(0x12345678);
  print_bits(w2.hi);
  print_bits(w2.lo)
}

// EXPECT:
// 0xDEADBEEF
// 0x1234
// 0x5678
