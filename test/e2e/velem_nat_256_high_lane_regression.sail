default Order dec

$include <prelude.sail>

val velem_nat : forall 'vl 'eb, 'vl > 0 & 'eb > 0 & 'vl >= 'eb.
  (int('eb), bits('vl), nat) -> bits('eb)
function velem_nat(eb, v, i) = (v >> (i * eb))[('eb - 1) .. 0]

function main() -> unit = {
  let v : bits(256) = 0xaa0000000000000000000000000000bb00000000000000cc00000000000000dd;
  print_bits(velem_nat(8, v, 0));
  print_bits(velem_nat(8, v, 1));
  print_bits(velem_nat(8, v, 8));
  print_bits(velem_nat(8, v, 9));
  print_bits(velem_nat(8, v, 16));
  print_bits(velem_nat(8, v, 31));
}

// EXPECT:
// 0xDD
// 0x00
// 0xCC
// 0x00
// 0xBB
// 0xAA
