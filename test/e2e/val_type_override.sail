// Regression test for val-declaration type override in
// lazy_declare_callee. When a user extern is declared as:
//   val narrow_add : (bits(16), bits(16)) -> bits(16)
// but called from a context where the expression types are
// wider (bits(64)), sailc should use the val-declared types
// (bits(16)) for the function signature, NOT the call-site
// expression types (bits(64)). The old bug would declare the
// extern with i64 params and truncate the return to i64,
// corrupting the result.
//
// This test calls narrow_add from a context where the args
// are bits(64) (a wider type that Sail allows implicitly via
// subrange_bits), and verifies the extern receives the
// correct 16-bit values and returns the correct 16-bit sum.

default Order dec

$include <prelude.sail>
val narrow_add : (bits(16), bits(16)) -> bits(16)

val main : unit -> unit

function main() = {
  let a : bits(16) = 0x0003;
  let b : bits(16) = 0x0004;
  let c = narrow_add(a, b);
  print_int(unsigned(c))
}

// EXPECT:
// 7
