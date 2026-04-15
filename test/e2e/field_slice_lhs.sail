// Bitvector slice assignment on a struct field: \`r.value[hi..lo]
// = rhs\`. Previously fell through to the no-op default since the
// slice-LHS handler only matched a Var base. Build the merged
// bitvector inline and write it back via update_field_chain.

default Order dec

$include <prelude.sail>
struct Reg = { value : bits(32), tag : int }
register r : Reg

val main : unit -> unit

function main() = {
  r = struct { value = 0, tag = 7 };
  r.value[7..0]   = 0xab;
  r.value[15..8]  = 0xcd;
  r.value[31..16] = 0xdead;
  print_bits(r.value);
  print_int(r.tag);
  // Sibling field still intact.
  r.value[15..0] = 0x1234;
  print_bits(r.value);
  print_int(r.tag)
}

// EXPECT:
// 0xDEADCDAB
// 7
// 0xDEAD1234
// 7
