// Nested StructLit inside another StructLit's field initializer.
// Previously the inner StructLit had no expected type pushed by
// its enclosing context, so it fell through to the field-set
// auto-detect path. That works for top-level let bindings but the
// outer StructLit lowering didn't push the field type as the
// expected type for its initializer expressions, so a nested
// register init like \`register o : Outer = struct { x = 10,
// inner = struct { a = 1, b = 2 } }\` lost the inner struct's
// values to undef.

default Order dec

$include <prelude.sail>
struct Inner = { a : int, b : int }
struct Outer = { x : int, inner : Inner }
register o : Outer = struct { x = 10, inner = struct { a = 1, b = 2 } }

val main : unit -> unit

function main() = {
  print_int(o.x);
  print_int(o.inner.a);
  print_int(o.inner.b);
  // Sibling-field write check.
  o.inner.a = 99;
  print_int(o.inner.a);
  print_int(o.inner.b)
}

// EXPECT:
// 10
// 1
// 2
// 99
// 2
