// Tests writing wide (>64-bit) values to memory through extern functions,
// then reading them back. This exercises the lbits conversion for wide
// bitvectors passed to memory write externs.

default Order dec

$include <prelude.sail>
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

val main : unit -> unit

function main() = {
  // Write a 128-bit value (built via concat) and read back
  let lo : bits(64) = 0x00000000CAFEBABE;
  let hi : bits(64) = 0x0000000089ABCDEF;
  let v128 : bits(128) = hi @ lo;
  mem_store(0x1000, 128, v128);
  let r128 : bits(128) = mem_load(0x1000, 128);
  let rlo : bits(64) = r128[63..0];
  let rhi : bits(64) = r128[127..64];
  print_int(unsigned(rlo[31..0]));  // 0xCAFEBABE = 3405691582
  print_int(unsigned(rhi[31..0]));  // 0x89ABCDEF = 2309737967

  // Write a 256-bit value (simulates PUSHAL with 8 x 32-bit registers)
  let r0 : bits(32) = 0x11111111;
  let r1 : bits(32) = 0x22222222;
  let r2 : bits(32) = 0x33333333;
  let r3 : bits(32) = 0x44444444;
  let r4 : bits(32) = 0x55555555;
  let r5 : bits(32) = 0x66666666;
  let r6 : bits(32) = 0x77777777;
  let r7 : bits(32) = 0x88888888;
  let v256 : bits(256) = r0 @ r1 @ r2 @ r3 @ r4 @ r5 @ r6 @ r7;
  mem_store(0x2000, 256, v256);
  let back : bits(256) = mem_load(0x2000, 256);

  // Read back individual 32-bit fields
  let f7 : bits(32) = back[31..0];    // r7
  let f6 : bits(32) = back[63..32];   // r6
  let f5 : bits(32) = back[95..64];   // r5
  let f4 : bits(32) = back[127..96];  // r4
  let f3 : bits(32) = back[159..128]; // r3
  let f2 : bits(32) = back[191..160]; // r2
  let f1 : bits(32) = back[223..192]; // r1
  let f0 : bits(32) = back[255..224]; // r0

  print_int(unsigned(f7));  // 0x88888888 = 2290649224
  print_int(unsigned(f0))   // 0x11111111 = 286331153
}

// EXPECT:
// 3405691582
// 2309737967
// 2290649224
// 286331153
