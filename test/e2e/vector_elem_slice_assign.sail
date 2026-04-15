// Bug from sail-x86's write_gpr_ref:
//   GPR[idx][7..0] = v
// — assigning to a sub-slice of a vector element. The smoke test
// of `mov al, 0x05; add al, 0x03; hlt` decodes correctly but
// leaves GPR[0]=0 because the slice writeback never lands in the
// underlying vector global.
//
// This is the minimal Sail shape: a register vector, a function
// that updates the low byte of element 0, and a check that the
// low byte (and only the low byte) actually changed.

default Order dec

$include <prelude.sail>
register V : vector(4, bits(64))

function setlow(idx : int, b : bits(8)) -> unit = {
  V[idx][7 .. 0] = b
}

val main : unit -> unit

function main() = {
  V[0] = 0x1122334455667780;
  V[1] = 0x00000000FFFFFF00;
  V[2] = 0xAAAAAAAAAAAAAAAA;
  V[3] = 0x0000000000000000;
  setlow(0, 0x42);
  setlow(2, 0x55);
  print_int(unsigned(V[0][7 .. 0]));   // 0x42 = 66
  print_int(unsigned(V[0][15 .. 8]));  // 0x77 = 119 (unchanged)
  print_int(unsigned(V[1][7 .. 0]));   // 0x00 = 0   (unchanged)
  print_int(unsigned(V[2][7 .. 0]));   // 0x55 = 85
  print_int(unsigned(V[2][15 .. 8]));  // 0xAA = 170 (unchanged)
  print_int(unsigned(V[3][7 .. 0]))    // 0x00 = 0   (unchanged)
}

// EXPECT:
// 66
// 119
// 0
// 85
// 170
// 0
