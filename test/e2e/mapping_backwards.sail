// Backwards-direction mappings. The parser synthesises a
// `<name>_backwards` companion function alongside the forward one
// when every clause's lhs/rhs are literal-shaped (so the flip is
// unambiguous). Real specs use this for assemblers and for
// pretty-print code that needs to round-trip values.

default Order dec

$include <prelude.sail>
mapping reg_name : bits(3) <-> string = {
  0b000 <-> "x0",
  0b001 <-> "ra",
  0b010 <-> "sp",
  0b011 <-> "gp"
}

mapping flag_char : bool <-> string = {
  true  <-> "y",
  false <-> "n"
}

val main : unit -> unit

function main() = {
  // Forward (already covered elsewhere — sanity check).
  print_endline(reg_name(0b010));         // "sp"
  print_endline(flag_char(true));         // "y"

  // Backwards: string -> bits / bool.
  print_endline(hex_str(unsigned(reg_name_backwards("x0"))));   // 0x0 (3-bit)
  print_endline(hex_str(unsigned(reg_name_backwards("ra"))));   // 0x1
  print_endline(hex_str(unsigned(reg_name_backwards("sp"))));   // 0x2
  print_endline(hex_str(unsigned(reg_name_backwards("gp"))));   // 0x3
  print_int(if flag_char_backwards("y") then 1 else 0);  // 1
  print_int(if flag_char_backwards("n") then 1 else 0)   // 0
}

// EXPECT:
// sp
// y
// 0x0
// 0x1
// 0x2
// 0x3
// 1
// 0
