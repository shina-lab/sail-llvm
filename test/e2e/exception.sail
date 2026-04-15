default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_endline("before");
  try {
    throw 42
  } catch {
    _ => print_endline("caught!")
  };
  print_endline("after")
}

// EXPECT:
// before
// caught!
// after
