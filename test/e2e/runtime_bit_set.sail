// Tests bitvector single-bit assignment with a runtime index.
// v[n] = 0b1 where n is a runtime variable was silently dropped
// because the code only handled constant-index bit assignments.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Constant index (baseline)
  var x : bits(32) = 0x00000000;
  x[8] = 0b1;
  print_int(unsigned(x));  // expect 256

  // Runtime index
  var y : bits(32) = 0x00000000;
  let n : range(0, 31) = 8;
  y[n] = 0b1;
  print_int(unsigned(y));  // expect 256

  // Runtime index at bit 0
  var z : bits(32) = 0x00000000;
  let m : range(0, 31) = 0;
  z[m] = 0b1;
  print_int(unsigned(z));  // expect 1

  // Clear a bit with runtime index
  var w : bits(32) = 0xFFFFFFFF;
  let p : range(0, 31) = 4;
  w[p] = 0b0;
  print_int(unsigned(w));  // expect 0xFFFFFFEF = 4294967279

  // Set bit 31 with runtime index
  var v : bits(32) = 0x00000000;
  let q : range(0, 31) = 31;
  v[q] = 0b1;
  print_int(unsigned(v))   // expect 2147483648
}

// EXPECT:
// 256
// 256
// 1
// 4294967279
// 2147483648
