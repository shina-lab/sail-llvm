// Implicit-clause function whose body is `get_slice_int(W, n, 0)`
// (or `to_bits(W, n)`) on a constructor-pattern binding silently
// produced a Unit-returning function. Both prelude builtins return
// FBits whose width is the literal first argument, but
// infer_body_return_type's Call case had no entry for them and
// fell through to the overload-set / fn_global lookup which
// returned nullptr. The function inferred to Unit and the cache
// pinned ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type now hardcodes get_slice_int and
// to_bits / bits_of_int alongside the existing zero_extend /
// sign_extend / truncate hardcoding. Same shape: read the literal
// width from the first arg and return FBits with that width.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function low_byte(N(n))   = get_slice_int(8, n, 0)
function next_byte(N(n))  = get_slice_int(8, n, 8)
function as_word(N(n))    = to_bits(16, n)
function as_qword(N(n))   = to_bits(32, n)

val main : unit -> unit

function main() = {
    print_bits(low_byte(N(0xABCD)));    // 0xCD
    print_bits(low_byte(N(0x42)));      // 0x42
    print_bits(low_byte(N(0x100)));     // 0x00

    print_bits(next_byte(N(0xABCD)));   // 0xAB
    print_bits(next_byte(N(0x100)));    // 0x01

    print_bits(as_word(N(0x42)));       // 0x0042
    print_bits(as_word(N(0xABCD)));     // 0xABCD

    print_bits(as_qword(N(0x42)));      // 0x00000042
    print_bits(as_qword(N(0xCAFEBABE))) // 0xCAFEBABE
}

// EXPECT:
// 0xCD
// 0x42
// 0x00
// 0xAB
// 0x01
// 0x0042
// 0xABCD
// 0x00000042
// 0xCAFEBABE
