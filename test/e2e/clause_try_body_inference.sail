// Implicit-clause function whose body is `try { ... } catch { ... }`
// returned 0 for every input. The pre-inference walker resolves the
// constructor-pattern bindings via bind_pattern_for_inference, but
// the body itself is an ExprKind::Try and infer_body_return_type
// had no Try case. The walker bottomed out at Unit, the function
// inferred to Unit, and the cache pinned ret=Unit before any
// callsite looked it up.
//
// Fix: infer_body_return_type now handles ExprKind::Try by walking
// the success body first, then falling back to each catch arm body.
// The first non-Unit type wins, mirroring the surrounding Match
// arm walker.
//
// Adjacent variants:
//   * try with int success path + int catch arm;
//   * try whose success path uses the constructor binding;
//   * try whose catch arm has a literal int return.

default Order dec

$include <prelude.sail>
union pkt = { N : int }

function safe(N(n)) = try {
    if n < 0 then throw 999;
    n * 2
} catch {
    _ => -1
}

function safe2(N(n)) = try {
    if n == 0 then throw 0;
    100 / n
} catch {
    0 => -1,
    _ => -2
}

val main : unit -> unit

function main() = {
    print_int(safe(N(5)));    // 10
    print_int(safe(N(-3)));   // -1
    print_int(safe(N(0)));    // 0

    print_int(safe2(N(10)));  // 10
    print_int(safe2(N(0)));   // -1
    print_int(safe2(N(7)))    // 14
}

// EXPECT:
// 10
// -1
// 0
// 10
// -1
// 14
