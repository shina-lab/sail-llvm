// CRC-32 (IEEE 802.3) computed over a small "message" (4 bytes).
// Uses bits(32) throughout — Sail has no bitwise ops on int.

default Order dec

$include <prelude.sail>
function crc_step(crc : bits(32), byte : bits(32)) -> bits(32) = {
  var c : bits(32) = crc ^ byte;
  var i : int = 0;
  while i < 8 do {
    if c[0] == bitone then c = (c >> 1) ^ 0xedb88320
    else c = c >> 1;
    i = i + 1
  };
  c
}

function crc32(b0 : bits(32), b1 : bits(32), b2 : bits(32), b3 : bits(32)) -> bits(32) = {
  var crc : bits(32) = 0xffffffff;
  crc = crc_step(crc, b0);
  crc = crc_step(crc, b1);
  crc = crc_step(crc, b2);
  crc = crc_step(crc, b3);
  crc ^ 0xffffffff
}

val main : unit -> unit

function main() = {
  print_int(unsigned(crc32(0x00000061, 0x00000062, 0x00000063, 0x00000064)));
  print_int(unsigned(crc32(0x00000074, 0x00000065, 0x00000073, 0x00000074)));
  print_int(unsigned(crc32(0x00000000, 0x00000000, 0x00000000, 0x00000000)))
}

// EXPECT:
// 3984772369
// 3632233996
// 558161692
