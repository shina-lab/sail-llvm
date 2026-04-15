// 16-bit add-with-carry that computes flags from a 17-bit
// extended sum and stores them through a bitfield register.
// Combines wide-bv arith, slice extraction, conditional bit
// computation, and bitfield field writes.

default Order dec

$include <prelude.sail>
bitfield Flags : bits(8) = {
  cf : 0 .. 0, zf : 1 .. 1, sf : 2 .. 2
}
register flags : Flags

function set_flags(result : bits(16), carry : bits(1)) -> unit = {
  flags.cf = carry;
  flags.zf = if result == 0x0000 then 0b1 else 0b0;
  flags.sf = result[15..15]
}

function adc(a : bits(16), b : bits(16)) -> bits(16) = {
  let s : bits(17) = zero_extend(17, a) + zero_extend(17, b);
  set_flags(s[15..0], s[16..16]);
  s[15..0]
}

val main : unit -> unit

function main() = {
  flags = Mk_Flags(0x00);
  let r1 = adc(0x1234, 0x5678);
  print_bits(r1);
  print_bits(flags.cf);
  print_bits(flags.zf);
  print_bits(flags.sf);
  let r2 = adc(0xffff, 0x0001);
  print_bits(r2);
  print_bits(flags.cf);
  print_bits(flags.zf);
  let r3 = adc(0x8000, 0x1000);
  print_bits(r3);
  print_bits(flags.sf)
}

// EXPECT:
// 0x68AC
// 0x0
// 0x0
// 0x0
// 0x0000
// 0x1
// 0x1
// 0x9000
// 0x1
