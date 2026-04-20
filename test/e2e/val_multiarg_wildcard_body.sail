// A Sail pattern for stub callbacks: `val f : (A, B, C) -> unit`
// declares f as a 3-arg function, and `function f(_) = ()` defines
// a body with a single wildcard that matches any argument shape.
// At call sites, `f(a, b, c)` passes 3 args.
//
// sema's arg-type check used to unwrap a single-Tuple Fn param
// only when `fd->n_params > 1`, which was false here (the wildcard
// is one Pattern). That caused each individual arg to be compared
// against the whole Tuple, yielding "argument has type X but
// parameter expects tuple". Fix: also unwrap when the call's arg
// count matches the Tuple's width.
//
// sail-riscv leans on this heavily for `val xxx = pure {cpp: ...}`
// hooks whose bodies are stub `(_) = ()` implementations (e.g.
// csr_full_write_callback, trap_callback).

default Order dec

$include <prelude.sail>

val my_hook : (string, bits(4), bits(8)) -> unit
function my_hook(_) = ()

function call_hook() -> unit = {
  my_hook("hi", 0xA, 0xBC)
}

val main : unit -> unit

function main() = {
  call_hook();
  print_endline("ok")
}

// EXPECT:
// ok
