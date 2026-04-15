// Tests read-modify-write patterns on mutable variables
// (simulating register updates like ADD r, imm).

default Order dec

$include <prelude.sail>
register r1 : bits(32)
register r2 : bits(64)

function add_to_r1(imm : bits(32)) -> unit = {
  r1 = r1 + imm
}

val main : unit -> unit

function main() = {
  r1 = 0x00003800;

  // Simulate: add $0x1c, %ebx
  add_to_r1(0x0000001c);
  print_int(unsigned(r1));  // 0x3800 + 0x1c = 0x381c = 14364

  add_to_r1(0x0000001c);
  print_int(unsigned(r1));  // 0x381c + 0x1c = 0x3838 = 14392

  add_to_r1(0x0000001c);
  print_int(unsigned(r1));  // 0x3838 + 0x1c = 0x3854 = 14420

  // Also test with register arrays (like GPR in x86 model)
  r2 = 0x0000000000003800;
  r2 = r2 + 0x000000000000001c;
  print_int(unsigned(r2[31..0]))  // low 32 bits = 0x381c = 14364
}

// EXPECT:
// 14364
// 14392
// 14420
// 14364
