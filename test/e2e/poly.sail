default Order dec

$include <prelude.sail>
// Polymorphic-bodied helper: returns either a or b depending on c.
// No type annotations on a/b — types come from the call site.
function pick(c, a, b) =
  if c then a else b

val main : unit -> unit

function main() = {
  print_int(pick(true, 10, 20));
  print_int(pick(false, 10, 20));
  print_bits(pick(true, 0xff, 0xaa));
  print_bits(pick(false, 0xff, 0xaa))
}

// EXPECT:
// 10
// 20
// 0xFF
// 0xAA
