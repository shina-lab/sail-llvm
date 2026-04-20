// A `mapping M : A <-> B` clause labeled `backwards` has pat/body
// already in backwards-direction shape: `backwards <rhs-pat> => <lhs-expr>`.
// The parser used to treat these the same as bidirectional clauses
// and flipped pat ↔ body via expr_to_pattern / pattern_to_expr,
// which inverts the clause back into a doubly-flipped shape — and
// also disallowed non-literal bodies (like `internal_error(...)`)
// even though a backwards-only clause is the natural place to put
// them.
//
// sail-riscv's encdec_cbie mapping uses this pattern:
//   private mapping encdec_cbie : cbie <-> bits(2) = {
//     CBIE_ILLEGAL    <-> 0b00,
//     CBIE_EXEC_FLUSH <-> 0b01,
//     CBIE_EXEC_INVAL <-> 0b11,
//     backwards 0b10  => internal_error(__FILE__, __LINE__, "reserved"),
//   }
// so sailc used to error on the let-annotation check for callers
// like `let mCBIE : cbie = encdec_cbie(menvcfg[CBIE])` because the
// `backwards` arm poisoned the whole _backwards synthesis.

default Order dec

$include <prelude.sail>

enum op_t = { OP_A, OP_B, OP_C }

mapping encdec_op : op_t <-> bits(2) = {
  OP_A <-> 0b00,
  OP_B <-> 0b01,
  OP_C <-> 0b11,
  backwards 0b10 => exit(),
}

function call_backward(b : bits(2)) -> unit = {
  let op : op_t = encdec_op(b);
  match op {
    OP_A => print_endline("a"),
    OP_B => print_endline("b"),
    OP_C => print_endline("c"),
  }
}

val main : unit -> unit

function main() = {
  call_backward(0b00);
  call_backward(0b01);
  call_backward(0b11)
}

// EXPECT:
// a
// b
// c
