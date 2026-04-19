default Order dec

$include <prelude.sail>

function opsize(flag : bit) -> int = {
  if flag == 0b0 then 64 else 32
}

function bad_high_half(flag : bit, a : bits(64), b : bits(64)) -> bits(64) = {
  let os = opsize(flag);
  if os == 64 then {
    let product : int = signed(a) * signed(b);
    let result : bits(64) = get_slice_int(64, product, 0);
    let w = get_slice_int(os * 2, product, 0);
    let high : bits(64) = w[127 .. 64];
    let _signbit = result[63];
    high
  } else {
    0x0000000000000000
  }
}

val main : unit -> unit

function main() -> unit = {
  let a : bits(64) = 0x0000000000000400;
  let b : bits(64) = 0xffffffffffe92edb;
  print_bits(bad_high_half(0b0, a, b))
}

// EXPECT:
// 0xFFFFFFFFFFFFFFFF
