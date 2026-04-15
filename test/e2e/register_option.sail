// Bug from sail-x86: a register of type option(...) was being
// represented as a flat scalar (no discriminant), so a match on
// the register's value always took the wrong arm. Found by
// running sailc against sail-x86's fetch_execute.sail, where
// `register next_rip : option(qword) = None()` then
// `RIP = match next_rip { Some(t) => t, None() => decode_pos }`
// always produced an undef RIP.

default Order dec

$include <prelude.sail>
register r : option(int) = None()

function read_r() -> int =
  match r {
    Some(v) => v,
    None() => -1
  }

val main : unit -> unit

function main() = {
  print_int(read_r());      // None() default → -1
  r = Some(42);
  print_int(read_r());      // Some(42)        → 42
  r = None();
  print_int(read_r());      // None() again    → -1
  r = Some(7);
  print_int(read_r())       // Some(7)         → 7
}

// EXPECT:
// -1
// 42
// -1
// 7
