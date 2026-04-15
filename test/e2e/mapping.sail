// Forward-direction mapping support. The Sail `mapping` declaration
// is lowered by the parser into a synthetic match-dispatched
// function over its parameter, so the rest of the pipeline sees a
// regular function. Real ISA specs use this for register-name
// pretty-printing in disassemblers.

default Order dec

$include <prelude.sail>
// Map a 3-bit register index to its conventional name.
mapping reg_name : bits(3) <-> string = {
  0b000 <-> "x0",
  0b001 <-> "ra",
  0b010 <-> "sp",
  0b011 <-> "gp",
  0b100 <-> "tp",
  0b101 <-> "t0",
  0b110 <-> "t1",
  0b111 <-> "t2"
}

// And a tiny opcode-name mapping for a 2-bit field.
mapping op_name : bits(2) <-> string = {
  0b00 <-> "ADD",
  0b01 <-> "SUB",
  0b10 <-> "AND",
  0b11 <-> "OR"
}

// Disassemble a 12-bit "op rd, rs" insn into a printable string.
// Layout: op(2) @ rd(3) @ rs(3) @ 0b0000
function disasm(insn : bits(12)) -> string = {
  let op : bits(2)  = insn[11..10];
  let rd : bits(3)  = insn[9..7];
  let rs : bits(3)  = insn[6..4];
  op_name(op) ^ " " ^ reg_name(rd) ^ ", " ^ reg_name(rs)
}

val main : unit -> unit

function main() = {
  // op=00 (ADD), rd=001 (ra), rs=010 (sp), tail 0000
  print_endline(disasm(0b00_001_010_0000));
  // op=01 (SUB), rd=011 (gp), rs=100 (tp)
  print_endline(disasm(0b01_011_100_0000));
  // op=10 (AND), rd=110 (t1), rs=111 (t2)
  print_endline(disasm(0b10_110_111_0000));
  // op=11 (OR),  rd=000 (x0), rs=101 (t0)
  print_endline(disasm(0b11_000_101_0000))
}

// EXPECT:
// ADD ra, sp
// SUB gp, tp
// AND t1, t2
// OR x0, t0
