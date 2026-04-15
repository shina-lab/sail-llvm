// Test `newtype` — single-constructor wrapper type.

default Order dec

$include <prelude.sail>
newtype myint = MyInt : int

function unwrap(MyInt(x) : myint) -> int = x

val main : unit -> unit

function main() -> unit = {
  let v : myint = MyInt(42);
  print_int(unwrap(v))
}

// EXPECT:
// 42
