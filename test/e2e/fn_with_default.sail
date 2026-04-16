default Order dec
$include <prelude.sail>

// Overloaded function with different behaviors
val foo_int : int -> int
function foo_int(n) = n * 2

val foo_bits : bits(8) -> bits(8)
function foo_bits(b) = b + 0x01

val foo_unit : unit -> int
function foo_unit() = 42

overload foo = {foo_int, foo_bits, foo_unit}

val main : unit -> unit
function main() = {
  print_int(foo(10));
  print_bits(foo(0x42));
  print_int(foo())
}

// EXPECT:
// 20
// 0x43
// 42
