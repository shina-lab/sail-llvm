default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_endline("hello, sail-llvm")
}

// EXPECT:
// hello, sail-llvm
