// User-defined union with the variant names Ok / Err. These names
// were previously short-circuited as stdlib stubs, so a user-declared
// `union { Ok, Err }` quietly emitted a constant 0 instead of building
// the union value. The fix is to let user variant defs shadow the
// stub list.

default Order dec

$include <prelude.sail>
union R = {
  Ok : int,
  Err : int
}

function check(n : int) -> R =
  if n >= 0 then Ok(n * 2) else Err(0 - n)

function describe(r : R) -> int =
  match r {
    Ok(v)  => v + 1000,
    Err(e) => 0 - e
  }

val main : unit -> unit

function main() = {
  print_int(describe(check(5)));
  print_int(describe(check(0 - 7)));
  print_int(describe(check(0)))
}

// EXPECT:
// 1010
// -7
// 1000
