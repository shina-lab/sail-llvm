// Regression: forward references between union types used to
// silently break pattern matching. When a union variant payload
// references another union that hasn't been registered yet,
// lower_type_node returned Unknown for the inner reference. The
// outer variant's payload list ended up with TypeKind::Unknown
// instead of TypeKind::Union, so test_pattern's Constructor case
// for the inner pattern saw `scrut_ty.k != SKind::Union` and
// always fell through to the wildcard arm. Every nested-pattern
// match silently produced the wrong arm.
//
// Fix: a name-only pre-pass inserts empty placeholder UnionInfo /
// EnumInfo entries before pass 1a. lower_type_node's union
// lookup then succeeds and returns the right TypeKind::Union with
// the correct struct_name_id; the actual variant payload list
// gets filled in when the inner type's own UnionDef runs.

default Order dec

$include <prelude.sail>
// nested is declared FIRST and references inner; without the
// pre-pass, inner is unresolvable here.
union nested = {
  Outer : (int, inner)
}

union inner = {
  A : int,
  B : string
}

function describe(n : nested) -> string = match n {
  Outer(0, A(_))       => "zero-a",
  Outer(_, B("hello")) => "outer-b-hello",
  Outer(_, B(_))       => "outer-b-other",
  Outer(_, A(_))       => "outer-a"
}

val main : unit -> unit

function main() = {
  print_endline(describe(Outer(0, A(7))));
  print_endline(describe(Outer(1, B("hello"))));
  print_endline(describe(Outer(1, B("world"))));
  print_endline(describe(Outer(1, A(42))));
  print_endline(describe(Outer(0, A(0))))
}

// EXPECT:
// zero-a
// outer-b-hello
// outer-b-other
// outer-a
// zero-a
