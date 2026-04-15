// bool_bit / bit_bool: Sail prelude mapping between bool and
// bits(1). Inlined at the SIR level so we don't need a runtime
// helper. sail-x86 uses these constantly to convert flag-style
// bools to flag-register bits.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_bits(bool_bit(true));
  print_bits(bool_bit(false));
  print_int(if bit_bool(0b1) then 1 else 0);
  print_int(if bit_bool(0b0) then 1 else 0)
}

// EXPECT:
// 0x1
// 0x0
// 1
// 0
