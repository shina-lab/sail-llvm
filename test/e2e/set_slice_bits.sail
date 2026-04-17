// set_slice(w_base, w_slice, base, start, slice): splice a slice
// into a wider bitvector base. The first arg is the base width
// (`implicit('n)` in the Sail val spec, so sema inserts it).
//   set_slice : forall 'n 'm.
//     (implicit('n), int('m), bits('n), int, bits('m)) -> bits('n)

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Splice 0xCC into bits 0..7 of 0xAABB, giving 0xAACC.
  print_bits(set_slice(16, 8, 0xAABB : bits(16), 0, 0xCC : bits(8)));
  // Splice 0xEE into bits 8..15, giving 0xEEBB.
  print_bits(set_slice(16, 8, 0xAABB : bits(16), 8, 0xEE : bits(8)));
  // Splice a 4-bit slice at position 4.
  print_bits(set_slice(16, 4, 0xAABB : bits(16), 4, 0x5 : bits(4)))
}

// EXPECT:
// 0xAACC
// 0xEEBB
// 0xAA5B
