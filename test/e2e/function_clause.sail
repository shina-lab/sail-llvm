// Multi-clause function dispatch via `function clause`. Each clause
// adds a match arm to a synthetic merged function whose body is a
// match over the parameters. Exercises:
//   - scattered val + clauses (one-arg int dispatch)
//   - clauses with literal patterns
//   - clauses with var patterns acting as catch-all
//   - clauses on bitvector inputs
//   - multi-arg clauses dispatched via tuple match

default Order dec

$include <prelude.sail>
scattered function op : int -> int

function clause op(1) = 10
function clause op(2) = 20
function clause op(_) = 0

val classify : bits(8) -> int
function clause classify(0x00) = 1
function clause classify(0xff) = 2
function clause classify(_)    = 3

val combine : (int, int) -> int
function clause combine(0, y) = y
function clause combine(x, 0) = x
function clause combine(x, y) = x + y

val main : unit -> unit

function main() = {
  print_int(op(1));
  print_int(op(2));
  print_int(op(3));
  print_int(classify(0x00));
  print_int(classify(0xff));
  print_int(classify(0x42));
  print_int(combine(0, 7));
  print_int(combine(7, 0));
  print_int(combine(3, 4))
}

// EXPECT:
// 10
// 20
// 0
// 1
// 2
// 3
// 7
// 7
// 7
