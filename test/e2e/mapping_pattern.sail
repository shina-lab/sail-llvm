// Mapping in pattern position. Real Sail decoder/disassembler code
// uses a mapping name as a pattern constructor to bind a named
// extracted field in one shot:
//
//   match insn { reg_name(rname) => ... }
//
// The IR builder detects mapping patterns by checking globals for
// the synthesised `<name>_backwards` companion. The match is
// treated as always succeeding (mappings used in pattern position
// are total in the common case); the inner pattern var is bound by
// calling the backwards function on the scrutinee.

default Order dec

$include <prelude.sail>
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

// Use the mapping pattern to bind a name extracted from a string
// scrutinee. The match always succeeds; the body uses the bound
// `idx` to print it.
function name_to_idx(s : string) -> bits(3) =
  match s {
    reg_name(idx) => idx
  }

// Round trip via mapping pattern + forward call.
function describe(s : string) -> string =
  match s {
    reg_name(idx) => reg_name(idx)
  }

val main : unit -> unit

function main() = {
  print_endline(hex_str(unsigned(name_to_idx("x0"))));   // 0x0
  print_endline(hex_str(unsigned(name_to_idx("ra"))));   // 0x1
  print_endline(hex_str(unsigned(name_to_idx("sp"))));   // 0x2
  print_endline(hex_str(unsigned(name_to_idx("t2"))));   // 0x7
  print_endline(describe("ra"));   // "ra"
  print_endline(describe("t1"))    // "t1"
}

// EXPECT:
// 0x0
// 0x1
// 0x2
// 0x7
// ra
// t1
