// Bitvector concat patterns in function clauses. This is the
// canonical ISA decoder shape: literal opcode bits concatenated with
// named register / immediate slices, dispatched via `function clause`
// over the raw instruction word.

default Order dec

$include <prelude.sail>
scattered function decode : bits(16) -> int

// Opcode 0b000 in the top 3 bits: ADD rd, rs where each reg is 3 bits
// and the remaining 7 bits are zero. We return rd * 100 + rs so the
// harness can read back both fields.
function clause decode(0b000 @ rd : bits(3) @ rs : bits(3) @ 0b0000000) =
  to_int(rd) * 100 + to_int(rs)

// Opcode 0b001: LDI rd, imm with a 3-bit reg and a 10-bit immediate.
// We return imm * 1000 + rd.
function clause decode(0b001 @ rd : bits(3) @ imm : bits(10)) =
  to_int(imm) * 1000 + to_int(rd)

// Opcode 0b010 0000 0000 0000 0: a fully-literal NOP-style encoding.
function clause decode(0b0100000000000000) = 42

// Anything else: -1
function clause decode(_) = -1

// Helper — the sir_build call-lowering resolves `unsigned` to the
// runtime's zero-extend-to-int, which is exactly what we want here
// for the 3 / 10-bit slices.
val to_int : bits('n) -> int
function to_int(x) = unsigned(x)

val main : unit -> unit

function main() = {
  // 0b000 @ 010 @ 011 @ 0000000  => ADD r2, r3 => 2*100 + 3 = 203
  print_int(decode(0b0000100110000000));
  // 0b001 @ 101 @ 0000010100 => LDI r5, 20 => 20*1000 + 5 = 20005
  print_int(decode(0b0011010000010100));
  // 0b0100000000000000 => NOP literal => 42
  print_int(decode(0b0100000000000000));
  // Anything else => -1
  print_int(decode(0b1111111111111111))
}

// EXPECT:
// 203
// 20005
// 42
// -1
