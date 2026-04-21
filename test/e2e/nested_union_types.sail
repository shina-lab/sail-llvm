// Unions that carry other unions by value in their variant
// payloads. cpp_emit's header emitter used to split union output
// into two phases — "no struct deps" first and "has struct deps"
// second — with no consideration for union-to-union dependencies,
// and within each phase it walked std::unordered_map in hash
// order. An Outer union whose variant held an Inner union could
// emit before Inner, and the generated .h failed to compile with
// "unknown type name 'Inner'" as soon as the C++ harness tried to
// include it.
//
// sail-riscv's `instruction` union (carried inside
// `ExecutionResult.Trap`) hit this path: the ABI test suite never
// exercised it because class_api tests stuck to scalar-only types.
// This test instantiates the generated class through the class-API
// runner so a miss here surfaces as a clang compile error on the
// emitted header, not a silent regression.

default Order dec

$include <prelude.sail>

union Inner = {
  I_A : int,
  I_B : bits(8),
  I_Empty : unit,
}

union Outer = {
  O_Wrap : Inner,
  O_Pair : (Inner, int),
  O_None : unit,
}

val main : unit -> unit

function main() = {
  let a : Outer = O_Wrap(I_A(42));
  let b : Outer = O_Pair(I_B(0xAB), 7);
  match a {
    O_Wrap(I_A(n))  => print_endline(concat_str("wrap-a ", dec_str(n))),
    O_Wrap(I_B(_))  => print_endline("wrap-b"),
    O_Wrap(I_Empty()) => print_endline("wrap-empty"),
    O_Pair(_, _)    => print_endline("pair"),
    O_None()        => print_endline("none"),
  };
  match b {
    O_Pair(I_B(x), k) => {
      print_endline(concat_str("pair-b ", hex_str(unsigned(x))));
      print_int(k)
    },
    _                 => print_endline("other"),
  }
}

// EXPECT:
// wrap-a 42
// pair-b 0xab
// 7
