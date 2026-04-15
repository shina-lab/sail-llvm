// Regression: list elements that aren't FInt(64) — strings, lists,
// or any pointer-shaped value — got zeroed when stored in a list
// cell. The list runtime stores i64 heads; sir_build's Cons routing
// coerces the head value to FInt(64). The old coerce path saw
// src.k=Str / target.k=FInt and returned const_int(0) because
// width_of(Str) == 0 — falling into the "no usable width" branch.
//
// Fix: pointer-shaped types (Str, List) round-trip through FInt(64)
// as a SIR-level pass-through. The codegen layer's coerce_to
// already handles the actual ptrtoint / inttoptr at the LLVM level
// when the value flows into a slot of the wrong LLVM type.

default Order dec

$include <prelude.sail>
function describe_first(xs : list(string)) -> int = match xs {
  Nil()       => 0,
  Cons(h, _)  => string_length(h)
}

function describe_second(xs : list(string)) -> int = match xs {
  Cons(_, Cons(h, _)) => string_length(h),
  _                   => -1
}

val main : unit -> unit

function main() = {
  let xs : list(string) = [|"hello", "world!", ""|];
  print_int(describe_first(xs));     // 5
  print_int(describe_second(xs));    // 6
  print_int(describe_first([||]));   // 0  (empty list)
  print_int(describe_second([|"only"|])) // -1 (no second element)
}

// EXPECT:
// 5
// 6
// 0
// -1
