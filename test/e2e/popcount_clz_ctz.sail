// `count_leading_zeros`, `count_trailing_zeros`, `sail_popcount`:
// bit-count builtins from the prelude. sema lists all three.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(sail_popcount(0xFF : bits(8)));             // 8
  print_int(sail_popcount(0x0F : bits(8)));             // 4
  print_int(sail_popcount(0x00 : bits(8)));             // 0
  print_int(sail_popcount(0xABCD : bits(16)));          // 10

  print_int(count_leading_zeros(0x01 : bits(8)));       // 7
  print_int(count_leading_zeros(0xFF : bits(8)));       // 0
  print_int(count_leading_zeros(0x00 : bits(8)));       // 8

  print_int(count_trailing_zeros(0x80 : bits(8)));      // 7
  print_int(count_trailing_zeros(0x01 : bits(8)));      // 0
  print_int(count_trailing_zeros(0x00 : bits(8)))       // 8
}

// EXPECT:
// 8
// 4
// 0
// 10
// 7
// 0
// 8
// 7
// 0
// 8
