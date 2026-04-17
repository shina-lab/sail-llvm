// `bits_of_int(w, n)` / `int_of_bits(v)` — Sail prelude names.
// sema lists both. `int_of_bits` is the unsigned conversion
// (aliased to `unsigned`); `bits_of_int` takes a width and an int.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // bits_of_int(w, n): make bits(w) from int n, truncating if needed.
  let b8 : bits(8) = bits_of_int(8, 0xDEADBEEF);
  print_bits(b8);   // 0xEF

  let b16 : bits(16) = bits_of_int(16, 0xDEADBEEF);
  print_bits(b16);  // 0xBEEF

  // int_of_bits: convert to unsigned int.
  print_int(int_of_bits(0xAB : bits(8)));   // 171
  print_int(int_of_bits(0xFF : bits(8)))    // 255
}

// EXPECT:
// 0xEF
// 0xBEEF
// 171
// 255
