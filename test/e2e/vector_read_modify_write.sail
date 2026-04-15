// Tests read-modify-write on vector elements (simulating GPR array
// updates like the x86 model does: GPR[reg] = GPR[reg] + imm).

default Order dec

$include <prelude.sail>
register regs : vector(8, bits(64))

function write_reg(idx : int, v : bits(64)) -> unit = {
  regs[idx] = v
}

function read_reg(idx : int) -> bits(64) = {
  regs[idx]
}

// Simulates ADD to a 32-bit sub-register stored in a 64-bit GPR
function add_reg32(idx : int, imm : bits(32)) -> unit = {
  let old : bits(64) = regs[idx];
  let low32 : bits(32) = old[31..0];
  let result : bits(32) = low32 + imm;
  // Zero-extend the 32-bit result back to 64 bits (x86 behavior)
  regs[idx] = zero_extend(result)
}

val main : unit -> unit

function main() = {
  // Initialize reg 3 (EBX in x86) to 0x3800
  write_reg(3, 0x0000000000003800);
  print_int(unsigned(read_reg(3)[31..0]));  // 0x3800 = 14336

  // ADD $0x1c to reg 3
  add_reg32(3, 0x0000001c);
  print_int(unsigned(read_reg(3)[31..0]));  // 0x381c = 14364

  // ADD again
  add_reg32(3, 0x0000001c);
  print_int(unsigned(read_reg(3)[31..0]));  // 0x3838 = 14392

  // ADD again
  add_reg32(3, 0x0000001c);
  print_int(unsigned(read_reg(3)[31..0]));  // 0x3854 = 14420

  // ADD again - should reach 0x3870
  add_reg32(3, 0x0000001c);
  print_int(unsigned(read_reg(3)[31..0]))   // 0x3870 = 14448
}

// EXPECT:
// 14336
// 14364
// 14392
// 14420
// 14448
