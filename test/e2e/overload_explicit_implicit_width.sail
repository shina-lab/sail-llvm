// Regression: an overloaded call with an explicit numeric typevar arg,
// e.g. `velem('eb, ...)`, was being specialized under the surrounding
// expected result type instead of the caller's `'eb` binding. In the
// x86 model this collapsed byte compares to bit compares and broke
// AVX-512 mask generation.

default Order dec

$include <prelude.sail>
val cmp_u_pred : forall 'n, 0 < 'n & 'n <= 64. (bits('n), bits('n), range(0, 7)) -> bit
function cmp_u_pred(a, b, pred) = {
  let eq : bit = if a == b then bitone else bitzero;
  let lt : bit = if unsigned(b) > unsigned(a) then bitone else bitzero;
  match pred {
    0 => eq,
    1 => lt,
    2 => eq | lt,
    3 => 0b0,
    4 => ~(eq),
    5 => ~(lt),
    6 => ~(eq) & ~(lt),
    7 => 0b1,
  }
}

val velem_nat : forall 'vl 'eb, 'vl > 0 & 'eb > 0 & 'vl >= 'eb.
  (int('eb), bits('vl), nat) -> bits('eb)
function velem_nat(eb, v, i) = (v >> (i * eb))[('eb - 1) .. 0]

val velem_bits : forall 'vl 'eb 'ib, 'vl > 0 & 'eb > 0 & 'vl >= 'eb & 'ib > 0.
  (int('eb), bits('vl), bits('ib)) -> bits('eb)
function velem_bits(eb, v, i) = (v >> (unsigned(i) * eb))[('eb - 1) .. 0]

overload velem = {velem_nat, velem_bits}

val avx_pcmp_u : forall 'vl 'eb, 'vl in {128, 256, 512} & 'eb in {8, 16, 32, 64}.
  (int('eb), bits('vl), bits('vl), range(0, 7)) -> bits(64)
function avx_pcmp_u(eb, a, b, pred) = {
  var r : bits(64) = zeros();
  foreach (i from 0 to ('vl / 'eb - 1)) {
    r[i] = cmp_u_pred(velem('eb, a, i), velem('eb, b, i), pred)
  };
  r
}

val main : unit -> unit

function main() = {
  let a : bits(256) = zeros();
  let b : bits(256) =
    0x201f1e1d1c1b1a19 @
    0x1817161514131211 @
    0x100f0e0d000b0a09 @
    0x0807060504030201;
  print_int(unsigned(avx_pcmp_u(8, a, b, 0)))
}

// EXPECT:
// 2048
