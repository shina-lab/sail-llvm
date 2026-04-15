// `if b then (1, 0xFF : bits(8)) else (0, 0x00 : bits(8))` returned
// the wrong value when the function's declared return type was
// `(int, bits(8))`. Sema's BitsLit case returns `bits(0)` (a
// width-unspecified bitvector), so the literal `0xFF` propagated up
// as bits(0) and the if's tuple result type became `(int, bits(0))`
// which lowered to `{i64, b64}`. The if-handler then allocated a
// `{i64, b64}` slot, zext'd the actual b8 to b64 on store, and
// returned the wider value as `{i64, b8}` — the load read the high
// bytes of the wide slot and produced garbage.
//
// Fix: in the SIR If handler, after lowering the then-arm, refine
// the result_ty when sema's Tuple has default-width elements that
// the actual lowered then-arm gives concrete narrower widths for.
// The new check compares element widths and prefers the narrower
// concrete type from value_ty_for(tv) when the kinds match but
// the widths differ.
//
// Adjacent variants:
//   * tuple of (int, bits(8)) returned through if;
//   * three-element tuple with mixed bits widths;
//   * the same shape but using a function call return so the
//     declared return type is honored end-to-end.

default Order dec

$include <prelude.sail>
function go(b : bool) -> (int, bits(8)) =
    if b then (1, 0xFF) else (0, 0x00)

function go3(b : bool) -> (int, bits(8), bits(16)) =
    if b then (10, 0xAB, 0x1234) else (20, 0xCD, 0xABCD)

val main : unit -> unit

function main() = {
    let (a, b) = go(true);
    print_int(a); print_bits(b);
    let (a2, b2) = go(false);
    print_int(a2); print_bits(b2);

    let (x, y, z) = go3(true);
    print_int(x); print_bits(y); print_bits(z);
    let (x2, y2, z2) = go3(false);
    print_int(x2); print_bits(y2); print_bits(z2)
}

// EXPECT:
// 1
// 0xFF
// 0
// 0x00
// 10
// 0xAB
// 0x1234
// 20
// 0xCD
// 0xABCD
