default Order dec
$include <prelude.sail>

// Using constraint with multiple independent 'n
val cast_widen : forall 'n 'm, 'n >= 1 & 'm >= 'n. (int('m), bits('n)) -> bits('m)
function cast_widen(to_w, b) = zero_extend(b, to_w)

val main : unit -> unit
function main() = {
  let a : bits(4) = 0xA;
  let r8 : bits(8) = cast_widen(8, a);
  let r16 : bits(16) = cast_widen(16, a);
  let r32 : bits(32) = cast_widen(32, a);
  print_bits(r8);
  print_bits(r16);
  print_bits(r32);

  let b : bits(8) = 0xFF;
  let rr16 : bits(16) = cast_widen(16, b);
  let rr32 : bits(32) = cast_widen(32, b);
  print_bits(rr16);
  print_bits(rr32)
}

// EXPECT:
// 0x0A
// 0x000A
// 0x0000000A
// 0x00FF
// 0x000000FF
