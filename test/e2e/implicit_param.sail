// Bug from sail-x86: a function declared with `implicit('n)` as
// the first parameter, like
//   val phys_read : forall 'n, 'n > 0. (implicit('n), qword) -> bits('n)
//   function phys_read(n, addr) = ... __read_mem(addr, n) ...
// had its `n` source param bound to constant 0 in build_specialization
// instead of the typevar's concrete value. The body's reference to
// `n` then forwarded 0 to `__read_mem`, so the host returned no bytes
// and decoding garbage looped forever.

default Order dec

$include <prelude.sail>
// `n` is implicit but referenced from the body as a value: it must
// equal the typevar that names the return-type width. The fix
// binds the implicit param to the concrete value (8 / 16 / 64)
// rather than zero.
val width_of : forall 'n, 'n > 0. (implicit('n), bits('n)) -> int
function width_of(n, _b) = n

val main : unit -> unit

function main() = {
  let a : bits(8)  = sail_zeros(8);
  let b : bits(16) = sail_zeros(16);
  let c : bits(64) = sail_zeros(64);
  print_int(width_of(a));   // 8
  print_int(width_of(b));   // 16
  print_int(width_of(c))    // 64
}

// EXPECT:
// 8
// 16
// 64
