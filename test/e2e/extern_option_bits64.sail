// Regression for C++ reverse trampolines returning aligned unions like
// option(bits(64)). The wrapper used to copy the payload from offset 8
// (right after the tag) even though the payload union is alignas(16),
// so Some(v) came back as Some(0) on the Sail side.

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
