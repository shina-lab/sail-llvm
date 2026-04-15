// A bigger mini-x86 interpreter than mini_isa.sail. Adds 5 named
// registers (r0..r4), a unified write_reg dispatch, and a 5-opcode
// match (ADD/SUB/MUL/MVI/PRT) using a 32-bit instruction format
// decoded via a 4-field bitfield. Exercises the cross-section of
// bitfield + register-file dispatch + match-on-bits + sequential
// register updates.

default Order dec

$include <prelude.sail>
bitfield Insn : bits(32) = {
  opcode : 31 .. 24,
  rd     : 23 .. 16,
  rs1    : 15 .. 8,
  rs2    : 7  .. 0
}

register r0 : int = 0
register r1 : int = 0
register r2 : int = 0
register r3 : int = 0
register r4 : int = 0

function read_reg(idx : int) -> int =
  match idx { 0 => r0, 1 => r1, 2 => r2, 3 => r3, 4 => r4, _ => 0 }

function write_reg(idx : int, vv : int) -> unit =
  match idx {
    0 => r0 = vv, 1 => r1 = vv, 2 => r2 = vv,
    3 => r3 = vv, 4 => r4 = vv, _ => ()
  }

function execute(i : Insn) -> unit = {
  let op = unsigned(i.opcode);
  let rd = unsigned(i.rd);
  let rs1 = unsigned(i.rs1);
  let rs2 = unsigned(i.rs2);
  match op {
    0x01 => write_reg(rd, read_reg(rs1) + read_reg(rs2)),  // ADD
    0x02 => write_reg(rd, read_reg(rs1) - read_reg(rs2)),  // SUB
    0x03 => write_reg(rd, read_reg(rs1) * read_reg(rs2)),  // MUL
    0x04 => write_reg(rd, rs2),                             // MVI rd, imm
    0x05 => print_int(read_reg(rd)),                        // PRT rd
    _    => ()
  }
}

val main : unit -> unit

function main() = {
  execute(Mk_Insn(0x04010005));   // MVI r1, 5
  execute(Mk_Insn(0x04020007));   // MVI r2, 7
  execute(Mk_Insn(0x01030102));   // ADD r3, r1, r2 = 12
  execute(Mk_Insn(0x05030000));   // PRT r3 -> 12
  execute(Mk_Insn(0x03040302));   // MUL r4, r3, r2 = 84
  execute(Mk_Insn(0x05040000))    // PRT r4 -> 84
}

// EXPECT:
// 12
// 84
