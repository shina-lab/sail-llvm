// BitsLit literal widening at call sites. Previously a hex
// literal like \`0x4\` had its natural width 4 (one hex digit) and
// any function call passing it as a bits(64) param built a spec
// with i4 instead of i64, which then truncated all subsequent
// arithmetic. Two related fixes:
//
// 1. BitsLit lowering honours the surrounding expected type when
//    that expected type is FBits with a strictly larger width.
//    Same value, wider SIR type — no change in semantics.
// 2. The call-site expected_param_tys path skips polymorphic-width
//    Bits (\`bits('n)\` with no concrete width on the source
//    TypeNode), so passing 0xff to width_of(x : bits('n)) keeps
//    the natural width 8 instead of being widened to bits(64).

default Order dec

$include <prelude.sail>
function scaled(idx : bits(64), s : int) -> bits(64) =
  match s {
    1 => idx,
    2 => idx << 1,
    4 => idx << 2,
    _ => idx
  }

val main : unit -> unit

function main() = {
  print_bits(scaled(0x4, 1));   // 0x4
  print_bits(scaled(0x4, 2));   // 0x8
  print_bits(scaled(0x4, 4));   // 0x10
  print_bits(scaled(0x4, 99))   // 0x4 (default arm)
}

// EXPECT:
// 0x0000000000000004
// 0x0000000000000008
// 0x0000000000000010
// 0x0000000000000004
