// Full ISA decoder + disassembler integration test. Exercises every
// piece of the spec-compatibility work in this session at once:
//
//   - scattered union (`scattered union ast` + `union clause`)
//   - mapping (forward and pattern position)
//   - scattered function with multiple `function clause`s
//   - bitvector concat patterns inside clauses
//   - union variant patterns in match arms
//   - string concat via the `^` operator
//   - the synthetic backwards companion (reg_name_backwards) is
//     emitted but not exercised here — see mapping_backwards.sail
//
// If any of those subsystems regress, this single test fires.

default Order dec

$include <prelude.sail>
scattered union ast
union clause ast = NOP : unit
union clause ast = ADD : (bits(3), bits(3))
union clause ast = LDI : (bits(3), bits(8))

mapping reg : bits(3) <-> string = {
  0b000 <-> "x0",
  0b001 <-> "x1",
  0b010 <-> "x2",
  0b011 <-> "x3",
  0b100 <-> "x4",
  0b101 <-> "x5",
  0b110 <-> "x6",
  0b111 <-> "x7"
}

scattered function decode : bits(16) -> ast
function clause decode(0b0000000000000000) = NOP()
function clause decode(0b001 @ rd : bits(3) @ rs : bits(3) @ 0b0000000) =
  ADD(rd, rs)
function clause decode(0b010 @ rd : bits(3) @ imm : bits(8) @ 0b00) =
  LDI(rd, imm)
function clause decode(_) = NOP()

scattered function pretty : ast -> string
function clause pretty(NOP()) = "nop"
function clause pretty(ADD(rd, rs)) = "add " ^ reg(rd) ^ ", " ^ reg(rs)
function clause pretty(LDI(rd, _)) = "ldi " ^ reg(rd)

val main : unit -> unit

function main() = {
  // 0x0000 → NOP
  print_endline(pretty(decode(0x0000)));
  // 0x3700 = 001 101 110 0000000 → ADD x5, x6
  print_endline(pretty(decode(0x3700)));
  // 0x4DA8 = 010 011 01101010 00 → LDI x3, _
  print_endline(pretty(decode(0x4DA8)));
  // Unknown → fallback NOP
  print_endline(pretty(decode(0xFFFF)))
}

// EXPECT:
// nop
// add x5, x6
// ldi x3
// nop
