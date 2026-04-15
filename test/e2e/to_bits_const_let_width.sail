// `to_bits(WIDTH, n)` where WIDTH is a top-level `let WIDTH : int =
// 16` constant failed at link time with "undefined reference to
// to_bits". The to_bits inline only fired when children[0] was an
// IntLit; a Var (even one pointing at a constant let) fell through
// to a generic call lowering that emitted an extern with no body.
//
// Fix: extend the to_bits handler to also accept a Var that points
// at prog_.let_const_value, and to attempt eval_const_int_expr on
// arbitrary fold-able expressions. The width is then a compile-
// time constant just as for an IntLit, and the call lowers to a
// coerce of the value to the matching FBits width.

default Order dec

$include <prelude.sail>
let WIDTH : int = 16

function go(n : int) -> bits(16) = to_bits(WIDTH, n)

function go32(n : int) -> bits(32) = to_bits(WIDTH * 2, n)

val main : unit -> unit

function main() = {
    print_bits(go(43981));      // 0xABCD
    print_bits(go(0));          // 0x0000
    print_bits(go(65535));      // 0xFFFF

    print_bits(go32(4660));     // 0x00001234
    print_bits(go32(0))         // 0x00000000
}

// EXPECT:
// 0xABCD
// 0x0000
// 0xFFFF
// 0x00001234
// 0x00000000
