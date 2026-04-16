default Order dec
$include <prelude.sail>

type word_size : Int = 32

bitfield Status : bits(word_size) = {
  enable : 31,
  mode : 30 .. 28,
  ready : 0
}

register S : Status

val main : unit -> unit
function main() = {
  S = Mk_Status(0x00000000);
  S[enable] = bitone;
  S[mode] = 0b101;
  S[ready] = bitone;
  print_bits(S.bits);    // 0x50000001? Let me verify
                          // enable=bit 31 -> 0x80000000
                          // mode=bits 30..28 = 0b101 -> 0x50000000
                          // ready=bit 0 -> 0x00000001
                          // Total: 0xD0000001 (enable=1, mode=101)
  print_bits(S.enable);  // 0b1
  print_bits(S.mode);    // 0b101
  print_bits(S.ready)    // 0b1
}

// EXPECT:
// 0xD0000001
// 0b1
// 0b101
// 0b1
