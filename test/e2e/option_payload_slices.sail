default Order dec
$include <prelude.sail>

val read_word : unit -> option(bits(64))
function read_word() = Some(0xABCDEF0176543210)

val main : unit -> unit
function main() = match read_word() {
  Some(word) => {
    print_bits(word[63..32]);
    print_bits(0x12345678 @ word[31..0])
  },
  None() => ()
}

// EXPECT:
// 0xABCDEF01
// 0x1234567876543210
