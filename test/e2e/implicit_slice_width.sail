// A dynamic slice supplies the implicit width of a polymorphic call.
default Order dec

$include <prelude.sail>

val width_of : forall 'n, 'n > 0. (implicit('n), bits('n)) -> int
function width_of(n, value) = n

val probe : ({16, 32, 64}, bits(64)) -> int
function probe(os, value) = width_of(value[os - 1 .. 0])

register size : {16, 32, 64} = 16

val main : unit -> unit
function main() = {
  print_int(probe(size, 0x0123456789abcdef));
  size = 32;
  print_int(probe(size, 0x0123456789abcdef));
  size = 64;
  print_int(probe(size, 0x0123456789abcdef))
}

// EXPECT:
// 16
// 32
// 64
