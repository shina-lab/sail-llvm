// Tests a loop that increments a 32-bit counter and compares against
// a threshold — the pattern that gets stuck in sail-x86's real-mode
// setup code. Verifies that 32-bit arithmetic and comparison work
// correctly across multiple iterations.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  var ebx : bits(32) = 0x00003800;
  var count : int = 0;

  while unsigned(ebx) < 0x388c do {
    ebx = ebx + 0x0000001c;
    count = count + 1;
  };

  // 0x388c - 0x3800 = 0x8c = 140 decimal. 140 / 28 = 5 iterations
  print_int(count);
  print_int(unsigned(ebx))
}

// EXPECT:
// 5
// 14476
