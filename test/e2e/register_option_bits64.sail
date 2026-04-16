// Regression for option(bits(64)) payload typing in match arms.
// A builtin `option` value matched with `Some(v)` must bind `v` as
// bits(64), not as an integer placeholder from sema's builtin-union
// registry. sail-x86 uses this shape for registers like next_rip.

default Order dec

$include <prelude.sail>
type qword = bits(64)

register r : option(qword) = None()

function read_r(default_val : qword) -> qword = {
  let result : qword = match r {
    Some(v) => v,
    None() => default_val
  };
  result
}

val main : unit -> unit

function main() = {
  print_endline(string_of_bits(read_r(0x1122334455667788)));
  r = Some(0xAABBCCDD11223344);
  print_endline(string_of_bits(read_r(0x0)))
}

// EXPECT:
// 0x1122334455667788
// 0xAABBCCDD11223344
