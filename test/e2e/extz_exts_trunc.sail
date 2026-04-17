// riscv-sail style `extz` / `exts` / `trunc` aliases: zero-extend /
// sign-extend / truncate. sema lists all three. They are typically
// defined at the user level but might clash as builtins.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // extz widens with zeros
  print_bits(extz(16, 0xAB : bits(8)));   // 0x00AB
  // exts sign-extends
  print_bits(exts(16, 0x80 : bits(8)));   // 0xFF80
  print_bits(exts(16, 0x7F : bits(8)));   // 0x007F
  // trunc keeps low bits; upstream signature is `truncate(v, n)`.
  print_bits(trunc(0xABCD : bits(16), 4))  // 0xD
}

// EXPECT:
// 0x00AB
// 0xFF80
// 0x007F
// 0xD
