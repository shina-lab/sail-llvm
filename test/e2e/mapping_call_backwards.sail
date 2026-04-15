// Calling a `mapping name : Lhs <-> Rhs` as a plain function in the
// reverse direction (e.g. `let b : bits(2) = op(s)` where `s : string`)
// used to silently miscompile. parse_mapping synthesises both the
// forward function `op : Lhs -> Rhs` and the backwards companion
// `op_backwards : Rhs -> Lhs`, but the SIR call lowering for
// ExprKind::Call only ever resolved the bare name to the forward
// function. Specialising the forward body for a `str` argument left
// every literal-bits arm test as `const i1 0`, so the call returned
// zero regardless of input.
//
// Fix: in sir_build's user-call branch, when the resolved callee is a
// mapping (a `<name>_backwards` companion exists) AND the call arg's
// sema TypeKind doesn't match the forward param's TypeKind, redirect
// the call to the `_backwards` function. We compare TypeKind rather
// than full structural equality so the redirect is conservative —
// any matching-direction call still goes to the forward function.
//
// Detection happens before arg lowering so the eventual specialisation
// is built against the backwards signature, which already has the
// correct match arms.

default Order dec

$include <prelude.sail>
mapping op : bits(2) <-> string = {
  0b00 <-> "ADD",
  0b01 <-> "SUB",
  0b10 <-> "MUL",
  0b11 <-> "DIV"
}

// Backwards direction: string -> bits(2). The let annotation also
// exercises the `expected_param_tys` width plumbing so the spec key
// for op_backwards comes out as the right width.
function decode(s : string) -> unit = {
  let b : bits(2) = op_backwards(s);
  print_endline(hex_str(unsigned(b)))
}

// Forward direction: bits(2) -> string, same source name `op`.
// Should still resolve to the forward function (no mismatch).
function encode(b : bits(2)) -> unit = {
  print_endline(op(b))
}

val main : unit -> unit

function main() = {
  decode("ADD");   // 0x0
  decode("SUB");   // 0x1
  decode("MUL");   // 0x2
  decode("DIV");   // 0x3
  encode(0b00);    // ADD
  encode(0b11)     // DIV
}

// EXPECT:
// 0x0
// 0x1
// 0x2
// 0x3
// ADD
// DIV
