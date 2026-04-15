// `try { ... } catch { ... }` returning a tuple of (bits(8), bool)
// returned the wrong values when sema gave the try expression a
// `Tuple{?, Bool}` type. The Try handler allocated the result slot
// at sema's type, which lowered to `Tuple{Unit, Bool}`. The body's
// actual `Tuple{B8, Bool}` was then coerced into the wrong-width
// slot, the catch arm's `(0x00, false)` was likewise coerced wrong,
// and the caller saw garbage on both branches.
//
// Fix: in the SIR Try handler, lower the body BEFORE allocating the
// result slot, then narrow result_ty from the body's actual lowered
// SType when the kinds match but element widths/kinds differ. Same
// shape as the existing If-handler tuple narrowing fix.
//
// Adjacent variants exercised below:
//   * try with a tuple of (bits, bool) — the original probe;
//   * three-element tuple (bits, int, bool) to exercise the walk;
//   * a try whose success path uses a constructor binding.

default Order dec

$include <prelude.sail>
function safe(b : bits(8)) -> (bits(8), bool) = try {
    if b == 0x00 then throw 999;
    (b * 2, true)
} catch {
    _ => (0x00, false)
}

function trio(b : bits(8)) -> (bits(8), int, bool) = try {
    if b == 0x00 then throw 999;
    (b, unsigned(b), true)
} catch {
    _ => (0x00, 0, false)
}

union pkt = { N : int }

function from_pkt(N(n)) = try {
    if n < 0 then throw 999;
    (to_bits(8, n), true)
} catch {
    _ => (0x00 : bits(8), false)
}

val main : unit -> unit

function main() = {
    let (v, ok) = safe(0x10);
    print_bits(v); print_endline(if ok then "T" else "F");
    let (v2, ok2) = safe(0x00);
    print_bits(v2); print_endline(if ok2 then "T" else "F");

    let (a, b, c) = trio(0x42);
    print_bits(a); print_int(b); print_endline(if c then "T" else "F");
    let (a2, b2, c2) = trio(0x00);
    print_bits(a2); print_int(b2); print_endline(if c2 then "T" else "F");

    let (p1, q1) = from_pkt(N(7));
    print_bits(p1); print_endline(if q1 then "T" else "F");
    let (p2, q2) = from_pkt(N(-1));
    print_bits(p2); print_endline(if q2 then "T" else "F")
}

// EXPECT:
// 0x20
// T
// 0x00
// F
// 0x42
// 66
// T
// 0x00
// 0
// F
// 0x07
// T
// 0x00
// F
