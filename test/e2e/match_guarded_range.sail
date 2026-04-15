// Test that a polymorphic function `forall 'n. int('n) -> bits(8*'n)`
// returns the correct width for each specialization.
//
// Bug: read_mem(addr, 2) returns 0x0020 instead of 0x3920.
// The return type bits(8*'n) is truncated to 8 bits (the n=1 arm's
// width) instead of 16 bits for the n=2 specialization.

default Order dec

$include <prelude.sail>
register MEM : vector(256, bits(8))

val read_mem : forall 'n, 'n > 0. (bits(64), int('n)) -> bits(8 * 'n)
function read_mem(addr, n) = {
  let lo = unsigned(addr);
  match n {
    1 => MEM[lo],
    2 => MEM[lo + 1] @ MEM[lo],
    _ => zeros()
  }
}

val main : unit -> unit

function main() -> unit = {
  MEM[0] = 0x20;
  MEM[1] = 0x39;
  let v : bits(16) = read_mem(0x0000000000000000, 2);
  print_bits(v);
}

// EXPECT:
// 0x3920
