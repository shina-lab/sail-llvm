default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : bits(8) = 0x80;
  let b : bits(8) = 0x01;
  // In Sail, < on bits is unsigned (bitvector comparison).
  if a < b then print_endline("a<b") else print_endline("a>=b");
  if a > b then print_endline("a>b") else print_endline("a<=b")
}

// EXPECT:
// a>=b
// a>b
