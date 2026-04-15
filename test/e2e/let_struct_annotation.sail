// Regression: a `let x : Struct = struct { ... }` annotation didn't
// push the struct's SIR type onto the expected_ty_stack, so a nested
// StructLit on the rhs inherited the OUTER expression's expected
// type instead of the let-annotated one. The StructLit then looked
// up the wrong struct's field set, silently dropped fields whose
// names didn't match, and emitted zero placeholders for "missing"
// fields. Cross-function returns of nested structs ended up with
// every inner field zeroed.
//
// Fix: extend the let-binding's annotated-type handling to recognise
// TypeNodeKind::Named referring to a struct or union, lower it to
// the right SIR type, and push that onto expected_ty_stack while
// the rhs is lowered.

default Order dec

$include <prelude.sail>
struct Inner = { value : int }
struct Outer = { inner : Inner, count : int }

function build() -> Outer = {
  let i : Inner = struct { value = 42 };
  let o : Outer = struct { inner = i, count = 7 };
  o
}

val main : unit -> unit

function main() = {
  let r = build();
  print_int(r.count);          // 7
  print_int(r.inner.value);    // 42
  print_int(r.count + r.inner.value)  // 49
}

// EXPECT:
// 7
// 42
// 49
