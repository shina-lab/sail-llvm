// `function go(a : bits(5), b : bits(5)) -> bits(10) = a @ b` called
// with literal args `go(0x02, 0x03)` returned 0x203 instead of the
// expected 0x043. The literal `0x02` (2 hex digits) lowers to
// bits(8), and the call site lowering used the actual lowered arg
// type as the spec key — so the compiler built a `go$B8_B8` spec
// instead of using the declared `go$B5_B5` spec. Inside the wider
// spec the body `a @ b` for two bits(8) values produced a bits(16)
// intermediate, then the declared `bits(10)` return type forced a
// truncation that kept the wrong bits.
//
// Fix: at the call site, after lowering each arg, if the callee's
// declared param is a concrete-width bits type narrower than the
// lowered arg, coerce the arg down to that width and use the
// narrowed type for both the spec key and the call args. The spec
// key now matches the declared signature, so the body lowers with
// the right widths and the return-type coercion is a no-op.
//
// Adjacent variants below cover:
//   * Two bits(5) params concatenated to bits(10) (the original);
//   * One bits(5) and one bits(7) param concatenated to bits(12);
//   * A bits(4) param fed an 8-bit literal (single arg coerce).

default Order dec

$include <prelude.sail>
function concat10(a : bits(5), b : bits(5)) -> bits(10) = a @ b

function concat12(a : bits(5), b : bits(7)) -> bits(12) = a @ b

function take4(b : bits(4)) -> bits(4) = b

val main : unit -> unit

function main() = {
    print_bits(concat10(0x02, 0x03));    // 0x043
    print_bits(concat10(0x1F, 0x00));    // 0x3E0
    print_bits(concat10(0x00, 0x1F));    // 0x01F

    print_bits(concat12(0x02, 0x03));    // 5 bits 02 + 7 bits 03 = 00010_0000011 = 0x103
    print_bits(concat12(0x1F, 0x7F));    // 11111_1111111 = 0xFFF

    print_bits(take4(0xA));              // 0xA
    print_bits(take4(0x42))              // narrow to 0x2
}

// EXPECT:
// 0b0001000011
// 0b1111100000
// 0b0000011111
// 0x103
// 0xFFF
// 0xA
// 0x2
