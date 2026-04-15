// Register initializers: \`register R : T = expr\`. Previously
// parsed but completely dropped — every register zero-initialized.

default Order dec

$include <prelude.sail>
register a : int      = 100
register b : bits(8)  = 0xff
register c : int      = -7
register d : bits(16) = 0xdead

val main : unit -> unit

function main() = {
  print_int(a);
  print_bits(b);
  print_int(c);
  print_bits(d)
}

// EXPECT:
// 100
// 0xFF
// -7
// 0xDEAD
