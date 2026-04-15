// Implicit-clause function returning a bits value extracted from a
// constructor payload (e.g. `function ext(Word(w)) = w` where Word's
// payload is bits(16)) emitted a function whose return type was
// correct (b16) but whose call site treated the result as Unit. The
// caller printed garbage as a 64-bit value, even though the SIR for
// `ext$U3` itself was right.
//
// Root cause: the compile_module pre-inference walks `infer_body_
// return_type(fd->body)` to seed the spec cache with the right
// return type before main is lowered. The Match case of that walker
// recursed into each arm body but had no notion of constructor-
// pattern bindings, so `Leaf(n) => n` (where `n` is bound by Word(w),
// not by a function param) bottomed out at Unit. The cache was
// pinned at ret=Unit, main's call site picked up Unit, and the
// later body lowering of `ext` (which DID infer FBits 16 via the
// Match handler's now-pattern-aware fallback) couldn't retroactively
// fix main.
//
// Fix: infer_body_return_type's Match case now also walks each arm
// pattern via bind_pattern_for_inference, populating the same
// `infer_local_binds_` map the Match-handler fallback uses. The
// pre-inference and the body-lowering inference now agree, so the
// spec cache lands at the right return type before any callsite
// looks it up.
//
// Adjacent variants:
//   * Word(w) => w: identity through a single-payload constructor.
//   * Byte(b) => zero_extend(16, b): widening via a builtin call.
//   * Empty(): nullary variant + literal-bits return.

default Order dec

$include <prelude.sail>
union pkt = {
  Word : bits(16),
  Byte : bits(8),
  Empty : unit
}

function ext(Word(w)) = w
function ext(Byte(b)) = zero_extend(16, b)
function ext(Empty()) = 0x0000 : bits(16)

val main : unit -> unit

function main() = {
    print_bits(ext(Word(0xABCD)));
    print_bits(ext(Byte(0x42)));
    print_bits(ext(Empty()))
}

// EXPECT:
// 0xABCD
// 0x0042
// 0x0000
