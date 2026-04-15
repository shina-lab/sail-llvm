// Regression: a struct field type that referenced a forward-declared
// struct used to silently store an empty Tuple as the field type,
// because lower_type_node bakes the field list into the resulting
// Type at registration time. Pattern matching and field access on
// the forward-referenced struct then operated on the empty placeholder.
//
// Fix: re-run StructDef registration in a second sub-pass after the
// first pass-1a has populated every other type. The second iteration
// overwrites the stale field types with ones that resolve correctly.
// (UnionDef / EnumDef use the placeholder pre-pass route — they
// can't be re-run because their register_decl path appends, and
// running it twice would duplicate variants.)

default Order dec

$include <prelude.sail>
// Outer is declared FIRST and references Inner. Without the second
// sub-pass, Outer's `inner` field type was an empty Tuple and
// `o.inner.value` returned garbage.
//
// The test stays inside a single function — there's a separate
// pre-existing bug where returning a nested struct *across* a
// function call zeroes the inner struct's fields. That's
// orthogonal to forward references and tracked elsewhere.
struct Outer = { inner : Inner, count : int }
struct Inner = { value : int }

function f() -> int = {
  let i : Inner = struct { value = 10 };
  let o : Outer = struct { inner = i, count = 5 };
  o.count + o.inner.value
}

val main : unit -> unit

function main() = print_int(f())

// EXPECT:
// 15
