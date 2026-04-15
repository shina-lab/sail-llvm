// Tests that a function parameter doesn't get confused with
// a constant implicit-width value when passed to a downstream call.
// This is the bug pattern from write_gpr_ref → write_gpr in sail-x86.

default Order dec

$include <prelude.sail>
register R : int = 0

val set_r : int -> unit
function set_r(v) = R = v

val go : int -> unit
function go(v) = {
  set_r(v)
}

val main : unit -> unit

function main() = {
  go(1234);
  print_int(R)
}

// EXPECT:
// 1234
