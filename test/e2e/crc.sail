// CRC-32 (IEEE 802.3) computed over a small "message" (4 ints).

default Order dec

function crc_step(crc : int, byte : int) -> int = {
  var c : int = crc ^ byte;
  var i : int = 0;
  // 8 bit loop, polynomial 0xedb88320 (reversed CRC-32)
  while i < 8 do {
    if (c & 1) == 1 then c = (c >> 1) ^ 0xedb88320
    else c = c >> 1;
    i = i + 1
  };
  c
}

function crc32(b0 : int, b1 : int, b2 : int, b3 : int) -> int = {
  var crc : int = 0xffffffff;
  crc = crc_step(crc, b0);
  crc = crc_step(crc, b1);
  crc = crc_step(crc, b2);
  crc = crc_step(crc, b3);
  (crc ^ 0xffffffff) & 0xffffffff
}

function main() = {
  // Test against known CRC-32 outputs.
  // CRC32("abcd") = 0xed82cd11 = 3984772369
  print_int(crc32(97, 98, 99, 100));
  // CRC32("test") = 0xd87f7e0c = 3632233996
  print_int(crc32(116, 101, 115, 116));
  // CRC32("\x00\x00\x00\x00") = 0x2144df1c = 558161692
  print_int(crc32(0, 0, 0, 0))
}

// EXPECT:
// 3984772369
// 3632233996
// 558161692
