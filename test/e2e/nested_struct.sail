// Nested struct fields. The MakeTuple emitter previously emitted
// `undef` for any non-numeric field, so an inner struct constructed
// inline got dropped on its way into the outer struct.

default Order dec

$include <prelude.sail>
struct Inner = { a : int, b : int }
struct Outer = { inner : Inner, tag : int }

function get_tag(o : Outer) -> int = o.tag
function get_a(o : Outer) -> int   = o.inner.a
function get_b(o : Outer) -> int   = o.inner.b

val main : unit -> unit

function main() = {
  let o = struct { inner = struct { a = 1, b = 2 }, tag = 99 };
  print_int(get_tag(o));
  print_int(get_a(o));
  print_int(get_b(o));
  let o2 = struct { inner = struct { a = 100, b = 200 }, tag = 7 };
  print_int(get_tag(o2));
  print_int(get_a(o2));
  print_int(get_b(o2))
}

// EXPECT:
// 99
// 1
// 2
// 7
// 100
// 200
