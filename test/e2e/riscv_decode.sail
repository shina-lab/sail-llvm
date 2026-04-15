// Tiny RISC-V R-type instruction decoder. Real RISC-V instruction
// encodings, decoded via a 6-field bitfield and dispatched on a
// 3-tuple match (op, funct3, funct7). Stresses tuple-of-int
// patterns combined with bitfield-extracted values.

default Order dec

$include <prelude.sail>
bitfield RType : bits(32) = {
  funct7 : 31 .. 25,
  rs2    : 24 .. 20,
  rs1    : 19 .. 15,
  funct3 : 14 .. 12,
  rd     : 11 .. 7,
  opcode : 6 .. 0
}

function describe(i : RType) -> string = {
  let op = unsigned(i.opcode);
  let f3 = unsigned(i.funct3);
  let f7 = unsigned(i.funct7);
  let mnem = match (op, f3, f7) {
    (0x33, 0x0, 0x00) => "ADD",
    (0x33, 0x0, 0x20) => "SUB",
    (0x33, 0x7, 0x00) => "AND",
    (0x33, 0x6, 0x00) => "OR",
    (0x33, 0x4, 0x00) => "XOR",
    (0x33, 0x1, 0x00) => "SLL",
    (0x33, 0x5, 0x00) => "SRL",
    (0x33, 0x5, 0x20) => "SRA",
    _ => "?"
  };
  mnem ^ " x" ^ dec_str(unsigned(i.rd))
       ^ ", x" ^ dec_str(unsigned(i.rs1))
       ^ ", x" ^ dec_str(unsigned(i.rs2))
}

val main : unit -> unit

function main() = {
  // ADD x1, x1, x2 (0x002080b3): real RISC-V ADD encoding.
  print_endline(describe(Mk_RType(0x002080b3)));
  // SUB x1, x1, x2 (0x402080b3)
  print_endline(describe(Mk_RType(0x402080b3)));
  // AND x4, x5, x6 (0x0062f233)
  print_endline(describe(Mk_RType(0x0062f233)));
  // Unknown opcode falls back to "?".
  print_endline(describe(Mk_RType(0xffffffff)))
}

// EXPECT:
// ADD x1, x1, x2
// SUB x1, x1, x2
// AND x4, x5, x6
// ? x31, x31, x31
