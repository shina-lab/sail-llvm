// Top-level let constants computed via arithmetic on other
// constants. The previous sema only handled bare IntLit,
// BitsLit, simple negation, and 0-X subtraction. Now there's a
// general eval_const_expr helper that walks the standard arith /
// bitwise / shift call shapes recursively, so multi-step constant
// derivations like \`let TWENTY = TEN * 2\` work.

default Order dec

$include <prelude.sail>
let ZERO : int = 0
let ONE  : int = 1
let TEN  : int = ZERO + 10
let TWENTY : int = TEN * 2
let MASK : int = (1 << 8) - 1
let HEX  : int = 0xff & 0xf0

val main : unit -> unit

function main() = {
  print_int(ZERO);
  print_int(ONE);
  print_int(TEN);
  print_int(TWENTY);
  print_int(MASK);
  print_int(HEX)
}

// EXPECT:
// 0
// 1
// 10
// 20
// 255
// 240
