// `val f : T -> result(T, U)` followed later by `scattered function f`
// should keep the first val spec's signature — the scattered
// forward-declaration isn't meant to redeclare the type, only mark
// the name as extensible via `function clause f(...)`.
//
// The parser lowers `scattered function f` (no `:` annotation) to a
// typeless ValSpec decl. register_decl used to unconditionally
// overwrite globals[f] with Unknown, wiping the real Fn signature.
// The downstream effect was severe: in sail-riscv,
//   val write_CSR : (csreg, xlenbits) -> result(xlenbits, unit)
//   scattered function write_CSR
// lost the result(...) payload args, so a caller's
// `match write_CSR(...) { Ok(final_val) => ... }` bound final_val to
// the builtin prelude's int placeholder instead of xlenbits, breaking
// every overload call that consumed it.

default Order dec

$include <prelude.sail>

val write_thing : unit -> result(bits(64), unit)
scattered function write_thing

function clause write_thing() = Ok(0xDEADBEEF)

function test() -> unit = {
  match write_thing() {
    Ok(v) => {
      // v must be bits(64), not the prelude's int placeholder, for
      // this print_bits to type-check.
      print_bits(v)
    },
    Err(()) => print_endline("err")
  }
}

val main : unit -> unit

function main() = {
  test()
}

// EXPECT:
// 0x00000000DEADBEEF
