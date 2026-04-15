// Regression for user externs returning aligned unions like
// option(bits(64)). At the C ABI boundary these must use sret;
// otherwise the generated LLVM declaration disagrees with the C
// function ABI and the payload is corrupted.

default Order dec

$include <prelude.sail>
type qword = bits(64)

val lookup : qword -> option(qword)

function show_lookup(x : qword) -> unit = {
  match lookup(x) {
    Some(v) => print_int(unsigned(v)),
    None() => print_int(-1),
  }
}

val main : unit -> unit

function main() = {
  show_lookup(0x10);
  show_lookup(0x20)
}

// EXPECT:
// 4660
// 22136
