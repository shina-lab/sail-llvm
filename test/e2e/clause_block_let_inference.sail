// Implicit-clause function whose body is a Block of `let lo = ...;
// let hi = ...; hi @ lo` returned 0 for every input. The block's
// inner Lets stash their bindings into a flat statement sequence
// rather than chaining body fields, so the previous Let-aware
// version of infer_body_return_type only saw the *last* statement
// when walking the Block — the lo / hi names were never registered
// in infer_local_binds_ before the @-handler asked for their types.
// The body inferred to Unit, the cache pinned ret=Unit, and every
// callsite dropped the result.
//
// Fix: infer_body_return_type's Block case now walks every leading
// statement; for each `let` it computes the rhs type and threads
// the binding through bind_pattern_for_inference before recursing
// into the next statement. The block's overall value type comes
// from the final statement, exactly as before.
//
// Adjacent variants:
//   * Two intermediate let-bindings + final concat (the original
//     probe);
//   * One let + arith on the bound name to confirm Var resolution
//     of let-bound names works in the body inference walker too.

default Order dec

$include <prelude.sail>
union pkt = {
  W : bits(16),
  W2 : bits(16)
}

function go(W(b)) = {
    let lo = b[7..0];
    let hi = b[15..8];
    hi @ lo
}
function go(W2(b)) = {
    let m = b * 2;
    m
}

val main : unit -> unit

function main() = {
    print_bits(go(W(0xABCD)));
    print_bits(go(W(0x1234)));
    print_bits(go(W(0xFFFF)));
    print_bits(go(W2(0x0010)));
    print_bits(go(W2(0x0001)))
}

// EXPECT:
// 0xABCD
// 0x1234
// 0xFFFF
// 0x0020
// 0x0002
