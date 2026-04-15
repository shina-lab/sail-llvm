// ALU flag updates: a bitfield over an i8 register, three field
// assignments per call, and a conditional zf computation. Mirrors
// the sail-x86 RFLAGS update pattern after each arithmetic op.

default Order dec

$include <prelude.sail>
bitfield Flags : bits(8) = {
  cf : 0 .. 0,
  zf : 1 .. 1,
  sf : 2 .. 2,
  of : 3 .. 3
}

register flags : Flags

function update_flags(result : bits(8), carry : bits(1)) -> unit = {
  let zf : bits(1) = if result == 0x00 then 0b1 else 0b0;
  let sf : bits(1) = result[7..7];
  flags.cf = carry;
  flags.zf = zf;
  flags.sf = sf
}

val main : unit -> unit

function main() = {
  flags = Mk_Flags(0x00);
  update_flags(0x05, 0b0);
  print_bits(flags.cf); print_bits(flags.zf); print_bits(flags.sf);
  update_flags(0x00, 0b1);
  print_bits(flags.cf); print_bits(flags.zf); print_bits(flags.sf);
  update_flags(0x80, 0b0);
  print_bits(flags.cf); print_bits(flags.zf); print_bits(flags.sf)
}

// EXPECT:
// 0x0
// 0x0
// 0x0
// 0x1
// 0x1
// 0x0
// 0x0
// 0x0
// 0x1
