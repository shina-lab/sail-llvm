// Implicit-clause function whose body is `w.hi @ w.lo` (where `w`
// is a constructor-pattern binding to a struct value) returned 0
// for every input. The pre-inference walker resolves `w` to the
// struct SType via the constructor-pattern binder, but the field
// access `w.hi` is an ExprKind::Field and infer_body_return_type
// had no Field case. The walker bottomed out at Unit, the @
// handler then bottomed out too, the function inferred to Unit,
// and the cache pinned ret=Unit before any callsite looked it up.
//
// Fix: infer_body_return_type now handles ExprKind::Field. For a
// bitfield field name (registered in prog_.bitfield_field) it
// returns FBits with the registered hi..lo width. For a regular
// struct field it walks the receiver type, looks up the StructInfo
// by name id, and returns the field's stored SType. Falls back to
// Unit when the receiver isn't a registered tuple/struct.
//
// Adjacent variants:
//   * Struct payload with two bits fields concatenated;
//   * Struct payload with int field returned directly;
//   * Struct payload with a bool field used in an if condition.

default Order dec

$include <prelude.sail>
struct Word = { hi : bits(8), lo : bits(8) }
struct Tagged = { v : int, valid : bool }

union pkt = {
  W : Word,
  T : Tagged
}

function combine(W(w)) = w.hi @ w.lo
function combine(T(_)) = 0x0000 : bits(16)

function value_of(W(_)) = 0
function value_of(T(t)) = t.v

function valid_or(W(_), n : int)  = n
function valid_or(T(t), n : int)  = if t.valid then t.v else n

val main : unit -> unit

function main() = {
    print_bits(combine(W(struct { hi = 0xAB, lo = 0xCD })));    // 0xABCD
    print_bits(combine(W(struct { hi = 0x12, lo = 0x34 })));    // 0x1234
    print_bits(combine(T(struct { v = 0, valid = false })));    // 0x0000

    print_int(value_of(T(struct { v = 42, valid = true })));    // 42
    print_int(value_of(W(struct { hi = 0, lo = 0 })));          // 0

    print_int(valid_or(T(struct { v = 7, valid = true }), 99)); // 7
    print_int(valid_or(T(struct { v = 7, valid = false }), 99));// 99
    print_int(valid_or(W(struct { hi = 0, lo = 0 }), 5))        // 5
}

// EXPECT:
// 0xABCD
// 0x1234
// 0x0000
// 42
// 0
// 7
// 99
// 5
