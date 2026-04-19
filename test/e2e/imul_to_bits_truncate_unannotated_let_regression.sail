default Order dec

$include <prelude.sail>

val to_bits_truncate : forall 'l, 'l >= 0. (implicit('l), int) -> bits('l)
function to_bits_truncate(l, n) = get_slice_int(l, n, 0)

function opsize(flag : bit) -> int = {
  if flag == 0b0 then 64 else 32
}

function high_half(flag : bit, a : bits(64), b : bits(64)) -> bits(64) = {
  let os = opsize(flag);
  if os == 64 then {
    let product : int = signed(a) * signed(b);
    let w = to_bits_truncate(os * 2, product);
    w[127 .. 64]
  } else {
    0x0000000000000000
  }
}

val main : unit -> unit

function main() -> unit = {
  let a : bits(64) = 0x0000000000000400;
  let b : bits(64) = 0xffffffffffe92edb;
  print_bits(high_half(0b0, a, b))
}

// EXPECT:
// 0xFFFFFFFFFFFFFFFF
