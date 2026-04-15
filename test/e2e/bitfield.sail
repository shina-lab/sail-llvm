// `bitfield` declaration: parser previously skipped the body and
// produced an empty Decl, so Mk_<name> resolved as an undefined
// linker symbol and field access fell through to the const-zero
// fallback. Now bitfields are registered, the underlying type is
// aliased to bits(N), Mk_<name> is identity, and `.field` lowers
// to a slice of the parent value.

default Order dec

$include <prelude.sail>
bitfield Reg : bits(32) = {
  hi    : 31 .. 16,
  lo    : 15 .. 0,
  byte0 : 7  .. 0,
  byte1 : 15 .. 8
}

val main : unit -> unit

function main() = {
  let r = Mk_Reg(0xDEADBEEF);
  print_bits(r.hi);
  print_bits(r.lo);
  print_bits(r.byte0);
  print_bits(r.byte1);
  let r2 = Mk_Reg(0x12345678);
  print_bits(r2.hi);
  print_bits(r2.byte0);
  // Field assignment on a mutable bitfield.
  var r3 = Mk_Reg(0xDEADBEEF);
  r3.hi = 0xCAFE;
  print_bits(r3.hi);
  print_bits(r3.lo)
}

// EXPECT:
// 0xDEAD
// 0xBEEF
// 0xEF
// 0xBE
// 0x1234
// 0x78
// 0xCAFE
// 0xBEEF
