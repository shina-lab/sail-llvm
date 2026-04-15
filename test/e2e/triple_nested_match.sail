// Three layers of nested match: outer matches a Maybe-like
// union, the inner matches the second Maybe, and the
// innermost matches a 3-variant op union (without parens).
// Combines polymorphic-default match result types, nullary
// union variant patterns, and Num(v) variants with int
// payloads in one program.

default Order dec

$include <prelude.sail>
union Op  = { Add, Sub, Mul }
union Val = { Num : int, NoVal : unit }

function compute(op : Op, a : Val, b : Val) -> Val =
  match a {
    NoVal() => NoVal(),
    Num(av) => match b {
      NoVal() => NoVal(),
      Num(bv) => match op {
        Add => Num(av + bv),
        Sub => Num(av - bv),
        Mul => Num(av * bv)
      }
    }
  }

function show(v : Val) -> int =
  match v {
    Num(n)  => n,
    NoVal() => -999
  }

val main : unit -> unit

function main() = {
  print_int(show(compute(Add, Num(3), Num(4))));
  print_int(show(compute(Sub, Num(10), Num(7))));
  print_int(show(compute(Mul, Num(5), Num(6))));
  print_int(show(compute(Add, NoVal(), Num(5))));
  print_int(show(compute(Add, Num(5), NoVal())))
}

// EXPECT:
// 7
// 3
// 30
// -999
// -999
