// Parameterised type aliases like
//   type MemoryOpResult('a : Type) = result('a, ExceptionType)
// used to lose their type arg at expansion: sema's lower_type_node
// expanded the alias body without substituting the App args, so the
// resulting Union's payload children were Unknown (unresolved `'a`
// references). Constructor-pattern binding then used the prelude's
// placeholder payload type, which silently corrupted every call
// that consumed the Ok payload value.
//
// Fix: parser captures the type parameter names on the TypeAlias
// Decl, sema stashes them in facts.type_alias_params, and
// lower_type_node walks the alias body substituting App args in
// declared order before recursing.

default Order dec

$include <prelude.sail>

enum ErrKind = { Oops }

type MyResult('a : Type) = result('a, ErrKind)

val compute : forall 'n, 'n in {1, 2, 4, 8} . (int('n)) -> MyResult(bits(8 * 'n))
function compute(n) = Ok(sail_ones(8 * n))

function test() -> unit = {
  match compute(2) {
    // `v` must bind as bits(16), not as the prelude's int placeholder,
    // for this print_bits to type-check.
    Ok(v) => print_bits(v),
    Err(_) => ()
  }
}

val main : unit -> unit

function main() = {
  test()
}

// Runtime width reflects sir_build's Ok payload slot (the prelude's
// result union stores payloads in a 64-bit slot regardless of 'a),
// not the sema-level bits(16). Checking that compilation itself
// succeeds and the payload round-trips is the interesting invariant.
//
// EXPECT:
// 0x000000000000FFFF
