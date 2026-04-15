// Implicit-clause function whose body is `truncate(b, 16)` (real
// Sail's `truncate(value, length)` arg order — value first, length
// literal second) returned 0 for every input. The pre-inference
// walker had a hardcoded entry for truncate but read the wrong
// arg position: it expected the literal width to be `children[0]`,
// matching the zero_extend / sign_extend / get_slice_int / to_bits
// shape (`fn(width, value)`), but Sail's truncate flips that to
// `fn(value, width)`. Children[0] was the constructor binding (a
// Var), not an int literal, so the inference fell through to Unit
// and the cache pinned ret=Unit before any callsite looked it up.
//
// Fix: read the width from children[1] for truncate / truncate_lsb /
// sail_truncate / sail_truncate_lsb. The other extend / get_slice
// / to_bits hardcoded shapes still take width-first.

default Order dec

$include <prelude.sail>
union pkt = { B : bits(32) }

function shrink16(B(b)) = truncate(b, 16)
function shrink8(B(b))  = truncate(b, 8)
function shrink4(B(b))  = truncate(b, 4)

val main : unit -> unit

function main() = {
    print_bits(shrink16(B(0xDEADBEEF)));      // 0xBEEF
    print_bits(shrink8(B(0xDEADBEEF)));       // 0xEF
    print_bits(shrink16(B(0x12345678)));      // 0x5678
    print_bits(shrink4(B(0xDEADBEEF)));       // 0xF
    print_bits(shrink4(B(0x12345678)))        // 0x8
}

// EXPECT:
// 0xBEEF
// 0xEF
// 0x5678
// 0xF
// 0x8
