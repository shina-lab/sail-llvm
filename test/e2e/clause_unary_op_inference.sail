// Implicit-clause function whose body is `~b` (bitwise complement
// on a constructor-pattern binding) returned 0 for every input.
// The pre-inference walker resolves `b` to FBits, but the body
// `Call ~(b)` is a unary call and infer_body_return_type's Call
// case had no `~` / `not_vec` shape — only the binary arith ops
// and the unary `neg`. The walker bottomed out at Unit, the
// function inferred to Unit, and the cache pinned ret=Unit.
//
// Fix: infer_body_return_type's Call case now also recognises the
// unary `~` / `not_vec` / `not_bool` shape and recurses into the
// single operand. Same shape as the existing unary `neg` handling.

default Order dec

$include <prelude.sail>
union pkt = { B : bits(8), Bo : bool }

function inv_b(B(b))  = ~(b)
function inv_b(Bo(_)) = 0x00 : bits(8)

function flip(Bo(b))  = not_bool(b)
function flip(B(_))   = false

val main : unit -> unit

function main() = {
    print_bits(inv_b(B(0x00)));    // 0xFF
    print_bits(inv_b(B(0xFF)));    // 0x00
    print_bits(inv_b(B(0x42)));    // 0xBD

    print_endline(if flip(Bo(true)) then "T" else "F");    // F
    print_endline(if flip(Bo(false)) then "T" else "F")    // T
}

// EXPECT:
// 0xFF
// 0x00
// 0xBD
// F
// T
