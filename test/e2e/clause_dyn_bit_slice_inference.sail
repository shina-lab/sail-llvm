// Implicit-clause function whose body is `b[i..i]` (a dynamic
// single-bit slice with a runtime index from a constructor binding)
// returned 0 for every input. The pre-inference walker resolves `b`
// to FBits via the constructor-pattern binder, but its Index case
// only handled the constant-index case (`b[hi..lo]` with int
// literal endpoints) and bottomed out at Unit for the dynamic
// case. The function then inferred to Unit and the cache pinned
// ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type's Index case now also recognises the
// dynamic single-bit slice shape — when both endpoint expressions
// are the same Var and the base is FBits, the result is FBits 1
// regardless of the runtime index value.
//
// Adjacent variants:
//   * b[i..i] with i a constructor binding (the original probe);
//   * b[i..i] with i bound by a let inside the body so the Var
//     resolves through infer_local_binds_;
//   * the constant-index case still returns the correct width.

default Order dec

$include <prelude.sail>
union pkt = { B : bits(16), I : int }

function bit_at(B(b), I(i)) = b[i..i]

function low_bit(B(b)) = b[0..0]

function let_bit(B(b)) = {
    let i = 4;
    b[i..i]
}

val main : unit -> unit

function main() = {
    print_bits(bit_at(B(0xABCD), I(0)));    // 0x1
    print_bits(bit_at(B(0xABCD), I(15)));   // 0x1
    print_bits(bit_at(B(0x0000), I(7)));    // 0x0

    print_bits(low_bit(B(0xABCD)));         // 0x1
    print_bits(low_bit(B(0xABCC)));         // 0x0

    print_bits(let_bit(B(0xABCD)));         // bit 4 of 0xABCD = 1100_1101 -> bit 4 = 0
    print_bits(let_bit(B(0xABDD)))          // bit 4 of 0xABDD: 1101_1101 -> bit 4 = 1
}

// EXPECT:
// 0b1
// 0b1
// 0b0
// 0b1
// 0b0
// 0b0
// 0b1
