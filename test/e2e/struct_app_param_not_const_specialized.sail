default Order dec

$include <prelude.sail>
struct Mask('n : Int), 'n > 0 = {
  bits : bits('n),
  zeroing : bit,
}

val choose_with_mask : forall 'vl 'n, 'vl > 0 & 'n > 0 & 'vl >= 'n & mod('vl, 'n) == 0.
  (Mask('n), bits('vl), bits('vl)) -> bits('vl)
function choose_with_mask(wm, a, b) = {
  if wm.zeroing == bitone then a else b
}

val forward_mask : forall 'vl 'n, 'vl > 0 & 'n > 0 & 'vl >= 'n & mod('vl, 'n) == 0.
  (Mask('n), bits('vl), bits('vl)) -> bits('vl)
function forward_mask(wm, a, b) = {
  choose_with_mask(wm, a, b)
}

val main : unit -> unit

function main() = {
  let wm : Mask(4) = struct { bits = 0b1010, zeroing = bitone };
  let got : bits(16) = forward_mask(wm, 0xA5F0, 0x1122);
  if got == 0xA5F0 then
    print_int(1)
  else {
    print_int(0);
    print_bits(got)
  }
}

// EXPECT:
// 1
