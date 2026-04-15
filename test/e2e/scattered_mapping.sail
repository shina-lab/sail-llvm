// Test scattered mapping clauses.

default Order dec

$include <prelude.sail>
union color = {
  Red : unit,
  Green : unit,
  Blue : unit
}

val color_bits : color <-> bits(2)
scattered mapping color_bits

mapping clause color_bits = Red()   <-> 0b00
mapping clause color_bits = Green() <-> 0b01
mapping clause color_bits = Blue()  <-> 0b10

end color_bits

val main : unit -> unit

function main() -> unit = {
  let r : bits(2) = color_bits(Red());
  let g : bits(2) = color_bits(Green());
  print_int(unsigned(r));
  print_int(unsigned(g))
}

// EXPECT:
// 0
// 1
