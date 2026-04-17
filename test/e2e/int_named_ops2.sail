// More named integer builtins: `add_int`, `sub_int`, `mult_int`,
// `neg_int`. These are the bare-named forms of the `+`, `-`, `*`,
// unary-`-` operator overloads in arith.sail. Sema lists them but
// nothing has to dispatch on these names today.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(add_int(3, 4));      // 7
  print_int(sub_int(10, 3));     // 7
  print_int(mult_int(6, 7));     // 42
  print_int(neg_int(5))          // -5
}

// EXPECT:
// 7
// 7
// 42
// -5
