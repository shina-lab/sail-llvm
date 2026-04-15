// Implicit-clause function whose body is a bitvector concat of two
// constructor-pattern bindings (`function combine(W(hi, lo)) = hi @
// lo`) returned 0 for every input. The return-type pre-inference
// walked the merged Match body and resolved `hi`/`lo` to FBits via
// the constructor-pattern binding helper, but the body itself
// (`hi @ lo`) is a Call to `@` and infer_body_return_type's Call
// case had no idea how to compute the result width. It fell through
// to Unit, the spec was cached at ret=Unit, and every callsite
// dropped the body's value.
//
// Fix: infer_body_return_type's Call case now recognises `@` and
// returns FBits with width = sum of operand widths. Combined with
// the existing constructor-pattern binding walker, a clause body
// shaped `hi @ lo` now reports the right return type before any
// callsite hits the cache.
//
// Adjacent variants:
//   * Two bits(8) operands -> bits(16);
//   * One bits(4) and one bits(12) -> bits(16);
//   * Three-way concat via nested @.

default Order dec

$include <prelude.sail>
union word = {
  W : (bits(8), bits(8)),
  Nibble : (bits(4), bits(12)),
  Triple : (bits(4), bits(4), bits(8))
}

function combine(W(hi, lo))           = hi @ lo
function combine(Nibble(hi, lo))      = hi @ lo
function combine(Triple(a, b, c))     = a @ b @ c

val main : unit -> unit

function main() = {
    print_bits(combine(W(0xAB, 0xCD)));               // 0xABCD
    print_bits(combine(W(0x12, 0x34)));               // 0x1234
    print_bits(combine(W(0xFF, 0x00)));               // 0xFF00
    print_bits(combine(Nibble(0xA, 0xBCD)));          // 0xABCD
    print_bits(combine(Triple(0x1, 0x2, 0x34)))       // 0x1234
}

// EXPECT:
// 0xABCD
// 0x1234
// 0xFF00
// 0xABCD
// 0x1234
