default Order dec
$include <prelude.sail>

struct Mask('n : Int), 'n > 0 = {
  lanes : bits('n),
  zeroing : bit
}

val make_mask : forall 'n, 'n in {4, 8, 16}. int('n) -> Mask('n)
function make_mask(n) = struct { lanes = ones(n), zeroing = 0b0 }

val show_mask : forall 'm, 'm > 0. Mask('m) -> unit
function show_mask(wm) = {
  print_int(length(wm.lanes));
  print_int('m);
  print_int(unsigned(wm.lanes))
}

function show_size(vl : {128, 256, 512}) -> unit = {
  let wm = make_mask(vl / 32);
  show_mask(wm)
}

val main : unit -> unit
function main() = {
  show_size(128);
  show_size(256);
  show_size(512)
}

// EXPECT:
// 4
// 4
// 15
// 8
// 8
// 255
// 16
// 16
// 65535
