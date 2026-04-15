// Repro for sail-x86's read_descriptor bug: extracting `selector[15..3]`
// from a 16-bit selector and concatenating it with `0b000` to recover
// the descriptor table byte offset. The expected behaviour is that
// selector 0x0008 (binary ...0000_1000) yields `index = 1` for the
// top 13 bits and `index @ 0b000 = 8`.

default Order dec

$include <prelude.sail>
function slice_only(selector : bits(16)) -> int = {
  let index : bits(13) = selector[15 .. 3];
  unsigned(index)
}

function concat_only(idx : bits(13)) -> int = {
  let off : bits(16) = idx @ 0b000;
  unsigned(off)
}

function full(selector : bits(16)) -> int = {
  let index : bits(13) = selector[15 .. 3];
  let off : bits(16) = index @ 0b000;
  unsigned(off)
}

val main : unit -> unit

function main() = {
  print_int(slice_only(0x0008));   // 1
  print_int(slice_only(0x0080));   // 16
  print_int(concat_only(0b0000000000001));  // 8
  print_int(concat_only(0b0000000010000));  // 128
  print_int(full(0x0008));   // 8
  print_int(full(0x0080))    // 128
}

// EXPECT:
// 1
// 16
// 8
// 128
// 8
// 128
