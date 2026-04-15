// Tiny RISC interpreter:
//   32-bit instructions, 16 GPR registers (r0..r15)
//   instruction format: opcode(4) | rd(4) | rs1(4) | rs2/imm(20)
//
// Opcodes:
//   0: ADD  rd, rs1, rs2  (rs2 is 4-bit reg index, low bits of operand)
//   1: ADDI rd, rs1, imm  (signed 20-bit immediate)
//   2: SUB  rd, rs1, rs2
//   3: SLL  rd, rs1, imm  (shift left logical)
//   4: PRT  rd            (print register rd)
//   5: HALT

default Order dec

$include <prelude.sail>
register r0 : int  register r1 : int  register r2 : int  register r3 : int
register r4 : int  register r5 : int  register r6 : int  register r7 : int
register r8 : int  register r9 : int  register r10 : int register r11 : int
register r12 : int register r13 : int register r14 : int register r15 : int

function read_reg(idx : int) -> int = {
  if idx == 0 then r0
  else if idx == 1 then r1
  else if idx == 2 then r2
  else if idx == 3 then r3
  else if idx == 4 then r4
  else if idx == 5 then r5
  else if idx == 6 then r6
  else if idx == 7 then r7
  else if idx == 8 then r8
  else if idx == 9 then r9
  else if idx == 10 then r10
  else if idx == 11 then r11
  else if idx == 12 then r12
  else if idx == 13 then r13
  else if idx == 14 then r14
  else r15
}

function write_reg(idx : int, v : int) -> unit = {
  if idx == 0 then r0 = v
  else if idx == 1 then r1 = v
  else if idx == 2 then r2 = v
  else if idx == 3 then r3 = v
  else if idx == 4 then r4 = v
  else if idx == 5 then r5 = v
  else if idx == 6 then r6 = v
  else if idx == 7 then r7 = v
  else if idx == 8 then r8 = v
  else if idx == 9 then r9 = v
  else if idx == 10 then r10 = v
  else if idx == 11 then r11 = v
  else if idx == 12 then r12 = v
  else if idx == 13 then r13 = v
  else if idx == 14 then r14 = v
  else r15 = v
}

function decode_op(instr : int) -> int = (instr >> 28) & 0xf
function decode_rd(instr : int) -> int = (instr >> 24) & 0xf
function decode_rs1(instr : int) -> int = (instr >> 20) & 0xf
function decode_imm(instr : int) -> int = instr & 0xfffff
function decode_rs2(instr : int) -> int = instr & 0xf

function execute(instr : int) -> int = {
  let op = decode_op(instr);
  let rd = decode_rd(instr);
  let rs1 = decode_rs1(instr);
  if op == 0 then {
    write_reg(rd, read_reg(rs1) + read_reg(decode_rs2(instr)));
    0
  } else if op == 1 then {
    write_reg(rd, read_reg(rs1) + decode_imm(instr));
    0
  } else if op == 2 then {
    write_reg(rd, read_reg(rs1) - read_reg(decode_rs2(instr)));
    0
  } else if op == 3 then {
    write_reg(rd, read_reg(rs1) << decode_imm(instr));
    0
  } else if op == 4 then {
    print_int(read_reg(rd));
    0
  } else if op == 5 then {
    1  // halt
  } else {
    0
  }
}

// Encode an instruction:
//   op << 28 | rd << 24 | rs1 << 20 | (rs2 or imm)
function enc_rrr(op : int, rd : int, rs1 : int, rs2 : int) -> int =
  (op << 28) | (rd << 24) | (rs1 << 20) | rs2

function enc_rri(op : int, rd : int, rs1 : int, imm : int) -> int =
  (op << 28) | (rd << 24) | (rs1 << 20) | (imm & 0xfffff)

function enc_r(op : int, rd : int) -> int =
  (op << 28) | (rd << 24)

val main : unit -> unit

function main() = {
  // Program: r1 = 5, r2 = 7, r3 = r1 + r2, r4 = r3 << 3, print r3 and r4
  execute(enc_rri(1, 1, 0, 5));      // ADDI r1, r0, 5
  execute(enc_rri(1, 2, 0, 7));      // ADDI r2, r0, 7
  execute(enc_rrr(0, 3, 1, 2));      // ADD  r3, r1, r2  -> 12
  execute(enc_rri(3, 4, 3, 3));      // SLL  r4, r3, 3   -> 96
  execute(enc_r(4, 3));              // PRT r3 -> 12
  execute(enc_r(4, 4));              // PRT r4 -> 96
  // Subtraction
  execute(enc_rri(1, 5, 0, 100));    // r5 = 100
  execute(enc_rrr(2, 6, 5, 1));      // r6 = r5 - r1 = 95
  execute(enc_r(4, 6))               // PRT r6 -> 95
}

// EXPECT:
// 12
// 96
// 95
