// Test that a signed multiplication producing a negative 32-bit
// result, when stored to a 64-bit register via zero_extend,
// clears the upper 32 bits.
//
// Mirrors x86's 3-operand IMUL: imul $0xfc,%ebx,%eax
// The 32-bit result should be zero-extended to 64 bits.

default Order dec

$include <prelude.sail>
register R : bits(64)

val main : unit -> unit

function main() -> unit = {
  // Simulate: EBX = 0x28 (40), immediate = 0xFC (-4 signed)
  // Product = 40 * -4 = -160 = 0xFFFFFF60 (32-bit)
  // Stored to 64-bit register via zero_extend:
  // R should be 0x00000000FFFFFF60, NOT 0xFFFFFFFFFFFFFF60

  let src : bits(32) = 0x00000028;      // 40
  let imm : bits(32) = 0xFFFFFFFC;      // -4 signed
  let product : int = signed(src) * signed(imm);
  let result : bits(64) = to_bits(64, product);
  R = zero_extend(result[31..0]);

  // Upper 32 bits must be zero
  let hi : bits(32) = R[63..32];
  print_int(unsigned(hi));  // must be 0

  // Lower 32 bits = 0xFFFFFF60
  let lo : bits(32) = R[31..0];
  print_int(unsigned(lo));  // must be 4294967136 = 0xFFFFFF60
}

// EXPECT:
// 0
// 4294967136
