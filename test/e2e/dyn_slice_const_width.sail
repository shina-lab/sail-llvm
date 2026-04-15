// `b[pos+7..pos]` (a dynamic-offset bit slice with a compile-time-
// constant WIDTH) returned the same value regardless of `pos` —
// the runtime always read bits 7..0. The slice handler folded both
// endpoints through eval_const_int_expr; when the offset was a
// runtime function arg, the fold failed and the handler fell
// through to "return v" (the unsliced base), which the caller's
// expected `bits(8)` return type then truncated to bit 0.
//
// Fix: in the slice handler, when const folding fails for both
// endpoints but the high endpoint has the shape `lo + N` (or `N +
// lo`) for the same lo expression and a literal int N, the slice
// width N+1 is still a compile-time constant. Lower the slice as
// `trunc((b >> lo), N+1)` so the result has the right fixed width
// and the runtime shift handles the dynamic offset.

default Order dec

$include <prelude.sail>
function get_byte(b : bits(32), pos : int) -> bits(8) = b[pos+7..pos]

function get_nibble(b : bits(32), pos : int) -> bits(4) = b[pos+3..pos]

function get_word(b : bits(32), pos : int) -> bits(16) = b[pos+15..pos]

val main : unit -> unit

function main() = {
    print_bits(get_byte(0xDEADBEEF, 0));    // 0xEF
    print_bits(get_byte(0xDEADBEEF, 8));    // 0xBE
    print_bits(get_byte(0xDEADBEEF, 16));   // 0xAD
    print_bits(get_byte(0xDEADBEEF, 24));   // 0xDE

    print_bits(get_nibble(0xDEADBEEF, 0));  // 0xF
    print_bits(get_nibble(0xDEADBEEF, 4));  // 0xE
    print_bits(get_nibble(0xDEADBEEF, 28)); // 0xD

    print_bits(get_word(0xDEADBEEF, 0));    // 0xBEEF
    print_bits(get_word(0xDEADBEEF, 16))    // 0xDEAD
}

// EXPECT:
// 0xEF
// 0xBE
// 0xAD
// 0xDE
// 0xF
// 0xE
// 0xD
// 0xBEEF
// 0xDEAD
