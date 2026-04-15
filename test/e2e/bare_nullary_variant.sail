// A union with three nullary variants used WITHOUT the trailing
// () in both expression and pattern positions. The parser
// doesn't have access to the symbol table and produces Var
// nodes for both, so test_pattern and bind_pattern_locals have
// to consult the union_variant_ref table to disambiguate.

default Order dec

$include <prelude.sail>
union Op = { Add, Sub, Mul }

function f(o : Op) -> int =
  match o {
    Add => 1,
    Sub => 2,
    Mul => 3
  }

val main : unit -> unit

function main() = {
  print_int(f(Add));
  print_int(f(Sub));
  print_int(f(Mul))
}

// EXPECT:
// 1
// 2
// 3
