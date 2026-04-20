// Parameterised type alias where the type parameter appears in an
// *expression position* inside the alias body — i.e. anywhere
// `parse_type_or_nexp_arg` wraps a bare `'a` into
// `TypeNodeKind::IntLit` (width_nexp = Var 'a) rather than leaving
// it as a Var TypeNode.
//
//   type MyResult('a : Type) = result('a, ErrKind)
//
// Inside `result('a, ...)` the first argument is parsed via
// parse_type_or_nexp_arg, which sees a leading `'a` token and emits
// an IntLit-wrapped node. The original substitute_type_params only
// matched bare `Var` / `Named` TypeNodes and left the IntLit path
// unsubstituted, so the Ok payload lowered as `int` (the IntLit
// placeholder default) instead of the App arg's concrete Bits
// width. Every `match compute(n) { Ok(v) => ... }` then bound `v`
// as int, breaking overload resolution and type-compat checks at
// every downstream callsite.
//
// sail-riscv's `MemoryOpResult`, `PTW_Result`, etc. all go through
// this path; before the fix the vmem / fetch code paths all flagged
// "argument has type int but parameter expects bits".

default Order dec

$include <prelude.sail>

enum ErrKind = { Oops }

type MyResult('a : Type) = result('a, ErrKind)

val compute : forall 'n, 'n in {1, 2, 4, 8} . (int('n)) -> MyResult(bits(8 * 'n))
function compute(n) = Ok(sail_ones(8 * n))

val isRVC : bits(16) -> bool
function isRVC(x) = true

function test() -> unit = {
  match compute(2) {
    Ok(v) => {
      // `v` must bind as bits(16) (the call-site instantiation of
      // bits(8 * 'n) with 'n=2) so the call to isRVC type-checks.
      if isRVC(v) then print_endline("rvc") else print_endline("notrvc")
    },
    Err(_) => print_endline("err")
  }
}

val main : unit -> unit

function main() = {
  test()
}

// EXPECT:
// rvc
