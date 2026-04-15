// Dynamic single-bit access on a fixed-width bitvector.
// Previously the FBits Index reader required a literal index, so
// `b[i]` inside a loop fell through to the no-op return-original-v
// branch and popcount always returned 0.

default Order dec

$include <prelude.sail>
val popcount : forall 'n. bits('n) -> int
function popcount(b) = {
  var count : int = 0;
  var i : int = 0;
  let len = length(b);
  while i < len do {
    if b[i] == 0b1 then count = count + 1;
    i = i + 1
  };
  count
}

val main : unit -> unit

function main() = {
  print_int(popcount(0xff : bits(8)));
  print_int(popcount(0xa5 : bits(8)));
  print_int(popcount(0x0 : bits(8)));
  print_int(popcount(0xffff : bits(16)));
  print_int(popcount(0xdeadbeef : bits(32)))
}

// EXPECT:
// 8
// 4
// 0
// 16
// 24
