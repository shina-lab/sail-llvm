default Order dec

$include <prelude.sail>
struct Mask('n : Int), 'n > 0 = {
  bits : bits('n),
  zeroing : bit,
}

val apply_mask : forall 'vl 'n, 'vl > 0 & 'n > 0 & 'vl >= 'n & mod('vl, 'n) == 0.
  (Mask('n), bits('vl), bits('vl)) -> bits('vl)
function apply_mask(wm, value, old) = {
  var r : bits('vl) = old;
  foreach (i from 0 to ('n - 1)) {
    let lo = i * ('vl / 'n);
    let hi = lo + 'vl / 'n - 1;
    if wm.bits[i] == bitone then
      r[hi..lo] = value[hi..lo]
    else if wm.zeroing == bitone then
      r[hi..lo] = zeros()
    else
      r[hi..lo] = old[hi..lo]
  };
  r
}

val main : unit -> unit

function main() = {
  let wm : Mask(4) = struct { bits = 0b1010, zeroing = bitzero };
  let old : bits(16) = 0x1122;
  let value : bits(16) = 0xA5F0;
  let got : bits(16) = apply_mask(wm, value, old);
  let want : bits(16) = 0xA1F2;
  if got == want then
    print_int(1)
  else {
    print_int(0);
    print_bits(got)
  }
}

// EXPECT:
// 1
