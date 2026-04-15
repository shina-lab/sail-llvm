// Regression: a polymorphic union variant whose payload type is a
// type variable like `Some : 'a` lowered the variant's SIR payload
// list to `[Unit]` (lower_type_into's default for unknown types).
// At pattern bind time we then read the variant payload at SType
// Unit, so the bound variable carried a vacuous unit value and any
// downstream use returned zero.
//
// String payloads happened to work because strings are stored as
// i64 pointers and the pointer-shaped coerce path passes them
// through unchanged. Int payloads (and any other non-pointer scalar)
// failed silently.
//
// Fix: at the bind/test sites, treat a Unit-typed variant payload
// slot as i64 — that's the actual underlying storage, and the
// codegen layer's coerce_to handles the LLVM-level shaping when the
// value flows into a slot of a more specific type.

default Order dec

$include <prelude.sail>
union option('a) = {
  None : unit,
  Some : 'a
}

function unwrap_int(o : option(int), d : int) -> int = match o {
  None()  => d,
  Some(x) => x
}

function unwrap_str_len(o : option(string)) -> int = match o {
  None()  => -1,
  Some(s) => string_length(s)
}

val main : unit -> unit

function main() = {
  print_int(unwrap_int(Some(42), 0));     // 42
  print_int(unwrap_int(Some(7), 0));      // 7
  print_int(unwrap_int(None(), 99));      // 99
  print_int(unwrap_str_len(Some("hi")));  // 2
  print_int(unwrap_str_len(None()))       // -1
}

// EXPECT:
// 42
// 7
// 99
// 2
// -1
