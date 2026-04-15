default Order dec

$include <prelude.sail>
register CF : bit = 0b0
register OF : bit = 0b0

function do_imul_dyn forall 'os, 'os in {16, 32, 64}. (os : int('os), a : bits('os), b : bits('os)) -> bits('os) = {
  let product : int = signed(sign_extend(a) : bits(64)) * signed(sign_extend(b) : bits(64));
  let w : bits('os * 2) = to_bits_truncate('os * 2, product);
  CF = if (w['os * 2 - 1 .. 'os] ^ sign_extend(w['os - 1])) == zeros() then 0b0 else 0b1;
  OF = CF;
  to_bits_truncate('os, product)
}

val main : unit -> unit

function main() -> unit = {
  let a : bits(64) = 0x0000000000000400;
  let b : bits(64) = 0xfffffffffff212e6;
  let r : bits(64) = do_imul_dyn(64, a, b);
  print_int(signed(r));
  print_endline(if CF == 0b1 then "cf=1" else "cf=0");
  print_endline(if OF == 0b1 then "of=1" else "of=0")
}

// EXPECT:
// -934569984
// cf=0
// of=0
