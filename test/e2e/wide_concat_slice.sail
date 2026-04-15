// Tests 80-bit concat and slice operations.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let hi : bits(64) = 0xFFFFFFFF8160F000;
  let lo : bits(16) = 0x007F;
  let v80 : bits(80) = hi @ lo;
  let base_back : bits(64) = v80[79..16];
  // 0x8160f000 = 2170613760
  print_int(unsigned(base_back[31..0]));
  // 0xffffffff = 4294967295
  print_int(unsigned(base_back[63..32]))
}

// EXPECT:
// 2170613760
// 4294967295
