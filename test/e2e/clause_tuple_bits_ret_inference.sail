// Implicit-clause function whose body is `(rd, imm)` (a tuple of
// constructor-pattern bindings) silently produced 64-bit garbage at
// every callsite. The two bound vars carry their FBits widths from
// the constructor's payload, but the function's return type was
// pinned at `Tuple{Unit, Unit}` because:
//
//   * sema's check_fundef body inference for the synth Match arm
//     produces `tuple{?, ?}` (Tuple of Unknowns) — the inner Vars
//     can't be resolved without the constructor-pattern binder.
//   * That Tuple type isn't TypeKind::Unknown so the SIR call-site
//     decl_concrete check accepted it and lowered it to
//     `Tuple{Unit, Unit}` instead of falling through to body
//     inference.
//   * Likewise the compile_module pre-infer pass only fired when
//     the global return was Unknown, missing the Tuple-of-Unknowns
//     shape entirely.
//   * And enqueue_from_signature only applied the override when the
//     existing ret kind was Unit, not when it was a Tuple of Units.
//
// Three-part fix:
//   * `decl_concrete` / `sema_concrete` in the call-site lowering
//     now reject any Tuple whose elements are Unknown, so the path
//     falls through to infer_body_return_type.
//   * compile_module's pre-infer condition now also fires for
//     Tuple-of-Unknowns and Bits-of-zero-width.
//   * enqueue_from_signature applies the caller-supplied override
//     when the existing ret is Unit OR a Tuple containing any
//     default-width element, not just plain Unit.
//
// Adjacent variants:
//   * Two-element tuple of bits returned via `(rd, imm)` — the
//     original probe;
//   * Three-element tuple to confirm the Tuple-element walker
//     works at higher arity;
//   * Tuple containing one bits and one int field.

default Order dec

$include <prelude.sail>
union opc = {
  Mov : (bits(4), bits(8)),
  Op3 : (bits(4), bits(4), bits(8)),
  Mix : (bits(8), int)
}

function ren(Mov(rd, imm))     = (rd, imm)
function ren3(Op3(a, b, imm))  = (a, b, imm)
function mix_ren(Mix(b, n))    = (b, n)

val main : unit -> unit

function main() = {
    let (a, b) = ren(Mov(0xA, 0x42));
    print_bits(a); print_bits(b);

    let (x, y, z) = ren3(Op3(0x1, 0x2, 0x34));
    print_bits(x); print_bits(y); print_bits(z);

    let (mb, mn) = mix_ren(Mix(0xFF, 99));
    print_bits(mb); print_int(mn)
}

// EXPECT:
// 0xA
// 0x42
// 0x1
// 0x2
// 0x34
// 0xFF
// 99
