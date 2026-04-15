// Tiny ISA: 32-bit instructions, 8 GPR registers, 4 opcodes.
//
//   instr layout: opcode(4) | dst(4) | src1(8) | src2(8) | imm(8)
//
//   opcode 0: ADD  rd, rs1, rs2     ; rd = rs1 + rs2
//   opcode 1: ADDI rd, rs1, imm     ; rd = rs1 + imm
//   opcode 2: SUB  rd, rs1, rs2     ; rd = rs1 - rs2
//   opcode 3: PRT  rd                ; print register rd

default Order dec

$include <prelude.sail>
register r0 : int
register r1 : int
register r2 : int
register r3 : int
register r4 : int
register r5 : int
register r6 : int
register r7 : int

function read_reg(idx : int) -> int =
  if idx == 0 then r0
  else if idx == 1 then r1
  else if idx == 2 then r2
  else if idx == 3 then r3
  else if idx == 4 then r4
  else if idx == 5 then r5
  else if idx == 6 then r6
  else r7

function write_reg(idx : int, v : int) -> unit =
  if idx == 0 then r0 = v
  else if idx == 1 then r1 = v
  else if idx == 2 then r2 = v
  else if idx == 3 then r3 = v
  else if idx == 4 then r4 = v
  else if idx == 5 then r5 = v
  else if idx == 6 then r6 = v
  else r7 = v

function execute(opcode : int, rd : int, rs1 : int, rs2 : int, imm : int) -> unit = {
  if opcode == 0 then
    write_reg(rd, read_reg(rs1) + read_reg(rs2))
  else if opcode == 1 then
    write_reg(rd, read_reg(rs1) + imm)
  else if opcode == 2 then
    write_reg(rd, read_reg(rs1) - read_reg(rs2))
  else if opcode == 3 then
    print_int(read_reg(rd))
  else
    ()
}

val main : unit -> unit

function main() = {
  // Initialize: r1 = 10, r2 = 20
  execute(1, 1, 0, 0, 10);
  execute(1, 2, 0, 0, 20);
  // r3 = r1 + r2 = 30
  execute(0, 3, 1, 2, 0);
  execute(3, 3, 0, 0, 0);
  // r4 = r3 + 100 = 130
  execute(1, 4, 3, 0, 100);
  execute(3, 4, 0, 0, 0);
  // r5 = r4 - r1 = 120
  execute(2, 5, 4, 1, 0);
  execute(3, 5, 0, 0, 0)
}

// EXPECT:
// 30
// 130
// 120
