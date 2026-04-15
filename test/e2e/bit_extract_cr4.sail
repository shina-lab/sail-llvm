// Tests single-bit extraction from a 64-bit register value.
// This pattern is used in sail-x86 for checking CR4.LA57 (bit 12)
// to determine 4-level vs 5-level paging.

default Order dec

$include <prelude.sail>
register CR4 : bits(64)

val main : unit -> unit

function main() = {
  // CR4 with LA57 (bit 12) set
  CR4 = 0x00000000000010B0;

  // Extract bit 12
  let la57_bit : bit = CR4[12];
  if la57_bit == 0b1 then
    print_int(5)   // 5-level paging
  else
    print_int(4);  // 4-level paging

  // Also test with LA57 clear
  CR4 = 0x00000000000000B0;
  let la57_bit2 : bit = CR4[12];
  if la57_bit2 == 0b1 then
    print_int(5)
  else
    print_int(4)
}

// EXPECT:
// 5
// 4
