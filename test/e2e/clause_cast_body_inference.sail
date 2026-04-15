// Implicit-clause function whose body is a chained `(0bXXXX :
// bits(N)) @ rd @ imm` returned 0 for every input. The pre-
// inference walker resolves the constructor-pattern bindings via
// bind_pattern_for_inference and the @-handler returns FBits when
// both operands are FBits — but the leftmost operand here is a
// `Cast` node `(0bXXXX : bits(N))` and infer_body_return_type had
// no Cast case. The walker bottomed out at Unit, the @-handler
// returned Unit, the function inferred to Unit, and the cache
// pinned ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type now handles ExprKind::Cast by
// reading the target TypeNode directly. For the common shapes —
// Bits with a literal or evaluable nexp width, Bool, and the
// integer family (Int / Atom / Range / IntLit) — it returns the
// corresponding SType without falling back to the inner expression.
//
// Adjacent variants:
//   * 4-bit literal cast as the leftmost operand of a 16-bit chain;
//   * 8-bit cast as the rightmost operand;
//   * cast inside a let so the binding takes the cast's type.

default Order dec

$include <prelude.sail>
union insn = {
  LdImm : (bits(4), bits(8)),
  Add   : (bits(4), bits(4))
}

function encode(LdImm(rd, imm)) = (0b0001 : bits(4)) @ rd @ imm
function encode(Add(rd, rs))    = rd @ rs @ (0xAA : bits(8))

// Both arms produce the same width (16 bits) so the merged
// function's spec return type is unambiguous; the cast inference
// is exercised by the leftmost-operand `tag` cast.
function with_let(LdImm(rd, imm)) = {
    let tag = (0b0010 : bits(4));
    tag @ rd @ imm
}
function with_let(Add(rd, rs)) = {
    let tag = (0b0011 : bits(4));
    tag @ rd @ rs @ (0x0 : bits(4))
}

val main : unit -> unit

function main() = {
    print_bits(encode(LdImm(0x3, 0x42)));     // 0x1342
    print_bits(encode(LdImm(0xF, 0x00)));     // 0x1F00
    print_bits(encode(Add(0x1, 0x2)));        // 0x12AA
    print_bits(with_let(LdImm(0x4, 0x55)));   // 0x2455
    print_bits(with_let(Add(0xA, 0xB)))       // 0x3AB0
}

// EXPECT:
// 0x1342
// 0x1F00
// 0x12AA
// 0x2455
// 0x3AB0
