// Count-leading-zeros (clz) on a 32-bit bitvector. Exercises a
// while loop with mutable counters, dynamic single-bit access,
// and an early return inside the loop.

default Order dec

$include <prelude.sail>
function clz(b : bits(32)) -> int = {
  var i : int = 31;
  while i >= 0 do {
    if b[i] == 0b1 then return 31 - i;
    i = i - 1
  };
  32
}

val main : unit -> unit

function main() = {
  print_int(clz(0xffffffff));  // 0
  print_int(clz(0x80000000));  // 0
  print_int(clz(0x40000000));  // 1
  print_int(clz(0x00000100));  // 23
  print_int(clz(0x00000001));  // 31
  print_int(clz(0x00000000))   // 32
}

// EXPECT:
// 0
// 0
// 1
// 23
// 31
// 32
