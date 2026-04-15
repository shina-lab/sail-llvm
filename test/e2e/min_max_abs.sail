// Sail prelude min / max / abs_int builtins. Same shape as the
// other bare-named runtime helpers — the user-facing name matches
// the LLVM symbol so the SIR Call lowering's fall-through path
// links them at runtime, and sema declares precise int signatures
// so call sites pick the right return type.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(min(5, 3));         // 3
  print_int(min(3, 5));         // 3
  print_int(min(0 - 10, 7));    // -10
  print_int(max(5, 3));         // 5
  print_int(max(3, 5));         // 5
  print_int(max(0 - 10, 7));    // 7
  print_int(abs_int(0));        // 0
  print_int(abs_int(42));       // 42
  print_int(abs_int(0 - 42))    // 42
}

// EXPECT:
// 3
// 3
// -10
// 5
// 5
// 7
// 0
// 42
// 42
