// A mini "x86-like" instruction interpreter built from many of the
// features sail-x86 itself uses: bitfields, register-file dispatch,
// match-on-bits, and bits-typed function parameters. Used as an
// integration test for everything that has to line up correctly.

default Order dec

$include <prelude.sail>
bitfield Inst : bits(32) = {
  opcode : 31 .. 24,
  rd     : 23 .. 16,
  rs1    : 15 .. 8,
  rs2    : 7  .. 0
}

register r0 : int register r1 : int register r2 : int register r3 : int

function read_reg(idx : bits(8)) -> int =
  match idx {
    0x00 => r0,
    0x01 => r1,
    0x02 => r2,
    0x03 => r3,
    _    => 0
  }

function write_reg(idx : bits(8), v : int) -> unit =
  match idx {
    0x00 => r0 = v,
    0x01 => r1 = v,
    0x02 => r2 = v,
    0x03 => r3 = v,
    _    => ()
  }

function execute(inst : Inst) -> unit = {
  match inst.opcode {
    0x01 => write_reg(inst.rd, read_reg(inst.rs1) + read_reg(inst.rs2)),  // ADD
    0x02 => write_reg(inst.rd, read_reg(inst.rs1) - read_reg(inst.rs2)),  // SUB
    0x03 => write_reg(inst.rd, read_reg(inst.rs1) * read_reg(inst.rs2)),  // MUL
    0xff => print_int(read_reg(inst.rs1)),                                 // PRT
    _    => ()
  }
}

val main : unit -> unit

function main() = {
  r1 = 5;
  r2 = 7;
  execute(Mk_Inst(0x01030102));   // r3 = r1 + r2 = 12
  execute(Mk_Inst(0x02030301));   // r3 = r3 - r1 = 7
  execute(Mk_Inst(0x03030302));   // r3 = r3 * r2 = 49
  execute(Mk_Inst(0xff000300));   // print r3 -> 49
  execute(Mk_Inst(0xff000100));   // print r1 -> 5
  execute(Mk_Inst(0xff000200))    // print r2 -> 7
}

// EXPECT:
// 49
// 5
// 7
