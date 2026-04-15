// Tests 80-bit memory read/write (LGDT/LIDT pattern).
// LGDT loads a 10-byte descriptor: 2 bytes limit + 8 bytes base.
// If the 80-bit read truncates above 64 bits, the base address is wrong.

default Order dec

$include <prelude.sail>
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

val main : unit -> unit

function main() = {
  // Test 1: 80-bit concat and slice without extern
  let base : bits(64) = 0xffffffff8160f000;
  let limit : bits(16) = 0x007f;
  let descriptor : bits(80) = base @ limit;
  let rb_limit : bits(16) = descriptor[15..0];
  let rb_base : bits(64) = descriptor[79..16];
  print_int(unsigned(rb_limit));        // 0x7f = 127
  print_int(unsigned(rb_base[31..0]));  // 0x8160f000 = 2170613760

  // Test 2: 80-bit round-trip through extern
  mem_store(0x1000, 80, descriptor);
  let readback : bits(80) = mem_load(0x1000, 80);
  let rb2_limit : bits(16) = readback[15..0];
  let rb2_base : bits(64) = readback[79..16];
  print_int(unsigned(rb2_limit));        // 0x7f = 127
  print_int(unsigned(rb2_base[31..0]));  // 0x8160f000 = 2170613760
  print_int(unsigned(rb2_base[63..32]))  // 0xffffffff = 4294967295
}

// EXPECT:
// 127
// 2170613760
// 127
// 2170613760
// 4294967295
