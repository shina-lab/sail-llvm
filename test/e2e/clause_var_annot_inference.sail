// Implicit-clause function whose body is a Block containing a typed
// `var` declaration (e.g. `var b : bits(8) = 0x00; ...; b`) returned
// the wrong-width result. The pre-inference walker's Block case
// handled `let` statements but always inferred the binding type
// from the rhs expression — and the rhs literal `0x00` lowers to
// FInt 64 (the default bits literal width without context), so the
// var was bound at i64 instead of bits(8). The function then
// inferred its return type as i64 and the cache pinned it before
// any callsite looked it up. Vector reads on the result printed as
// 64-bit integers instead of 8-bit bits.
//
// Fix: the Block walker now prefers the let/var's explicit type
// annotation when one is present. A small `sty_from_typenode_or_unit`
// helper translates the common TypeNode shapes (Bits with literal
// or evaluable nexp width, Bool, the integer family) into the
// matching SType. Falls back to rhs inference when no annotation
// or an unmodelled shape is given.
//
// Adjacent variants below cover:
//   * `var b : bits(8) = 0x00; ... b | ...` (the original probe);
//   * `var s : int = 0; ... s` to confirm int annotations still
//     work;
//   * `let x : bool = ...` for the bool path.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function bit_pattern(N(n)) = {
    var b : bits(8) = 0x00;
    foreach (i from 0 to (n - 1)) {
        b = b | ((0x01 : bits(8)) << i)
    };
    b
}

function tally(N(n)) = {
    var s : int = 0;
    foreach (i from 1 to n) {
        s = s + i
    };
    s
}

function any_pos(N(n)) = {
    let positive : bool = n > 0;
    positive
}

val main : unit -> unit

function main() = {
    print_bits(bit_pattern(N(0)));   // 0x00
    print_bits(bit_pattern(N(1)));   // 0x01
    print_bits(bit_pattern(N(4)));   // 0x0F
    print_bits(bit_pattern(N(8)));   // 0xFF

    print_int(tally(N(0)));          // 0
    print_int(tally(N(5)));          // 15
    print_int(tally(N(10)));         // 55

    print_endline(if any_pos(N(7)) then "T" else "F");   // T
    print_endline(if any_pos(N(0)) then "T" else "F");   // F
    print_endline(if any_pos(N(-3)) then "T" else "F")   // F
}

// EXPECT:
// 0x00
// 0x01
// 0x0F
// 0xFF
// 0
// 15
// 55
// T
// F
// F
