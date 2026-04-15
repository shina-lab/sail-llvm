// 32-bit instruction disassembler with a bitfield-decoded operand.
// Combines bitfield field reads, unsigned() lift to int, match
// returning string, and multi-arg string concat. Real-world shape
// of the kind of code sail-x86 generates for instruction printing.

default Order dec

$include <prelude.sail>
bitfield Insn : bits(32) = {
  opcode : 31 .. 24,
  rd     : 23 .. 16,
  imm    : 15 .. 0
}

function decode(i : Insn) -> string = {
  let op : int = unsigned(i.opcode);
  let rd : int = unsigned(i.rd);
  let imm : int = unsigned(i.imm);
  let mnemonic = match op {
    0x01 => "LD ",
    0x02 => "ST ",
    0x03 => "ADD",
    0x04 => "JMP",
    _    => "???"
  };
  mnemonic ^ " r" ^ dec_str(rd) ^ ", " ^ hex_str(imm)
}

val main : unit -> unit

function main() = {
  print_endline(decode(Mk_Insn(0x01010100)));
  print_endline(decode(Mk_Insn(0x02021234)));
  print_endline(decode(Mk_Insn(0x030affff)));
  print_endline(decode(Mk_Insn(0xff000000)))
}

// EXPECT:
// LD  r1, 0x100
// ST  r2, 0x1234
// ADD r10, 0xffff
// ??? r0, 0x0
