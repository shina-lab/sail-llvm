// Regression: width-polymorphic one-arg sign_extend used inside a
// wider arithmetic expression must infer the enclosing bits(N) width.
// This is the shape evex_kmask64 uses for aaa=0:
//   sign_extend(is_zero(...)) | read_kreg(...)
// Without contextual expected-type propagation into binop operands,
// sign_extend(0b1) lowered as width-1 and the OR produced 0x...0001
// instead of all ones.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(64) = sign_extend(0b1) | 0x1234;
  let y : bits(64) = sign_extend(0b0) | 0x1234;
  print_int(unsigned(x));
  print_int(unsigned(y))
}

// EXPECT:
// 18446744073709551615
// 4660
