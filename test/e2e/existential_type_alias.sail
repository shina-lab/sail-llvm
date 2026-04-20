// `type nfields = { 'q, nfields_range('q). int('q) }` — an existential
// type: quantifier-introduced typevar + constraint, body is the
// witness type. sail-riscv uses these as refinement wrappers over
// `int`. The parser used to drain the whole brace group and emit
// Unit, so `nf : nfields` locals ended up typed as Unit and every
// call that passed them produced "unit but parameter expects int".
//
// Fix: scan for the `.` at brace depth 0, drain the quantifier
// part, then parse the body type after the dot.

default Order dec

$include <prelude.sail>

type nfields = { 'q, 'q > 0 & 'q <= 8. int('q) }

function show(n : nfields) -> unit = {
  print_int(n)
}

val main : unit -> unit

function main() = {
  let x : nfields = 3;
  show(x)
}

// EXPECT:
// 3
