// A polymorphic ALU helper that mirrors sail-x86's alu_compute:
// takes (op, a : bits('n), b : bits('n)) and returns (result :
// bits('n), should_write_back : bool). The result is captured by
// a let-bound match arm. Combines several previously-broken
// shapes:
//
//  - polymorphic tuple return type (\`(bits('n), bool)\`)
//  - match arms each producing a tuple of (bits('n), bool)
//  - the match used to fall back to expected_ty_stack and pick
//    the function's polymorphic-default tuple instead of the
//    arm bodies' actual types
//
// Verified by exercising bits(8) and bits(16) instances of the
// same helper.

default Order dec

$include <prelude.sail>
val alu_op : forall 'n. (int, bits('n), bits('n)) -> (bits('n), bool)
function alu_op(op, a, b) =
  match op {
    1 => (a + b, true),     // ADD
    2 => (a - b, true),     // SUB
    3 => (a & b, true),     // AND
    4 => (a | b, true),     // OR
    5 => (a - b, false),    // CMP (don't write back)
    _ => (a, false)
  }

val main : unit -> unit

function main() = {
  let (r1, w1) = alu_op(1, 0x10 : bits(8), 0x20 : bits(8));
  print_int(unsigned(r1)); print_int(if w1 then 1 else 0);
  let (r2, w2) = alu_op(2, 0x30 : bits(8), 0x10 : bits(8));
  print_int(unsigned(r2)); print_int(if w2 then 1 else 0);
  let (r3, w3) = alu_op(5, 0x10 : bits(8), 0x10 : bits(8));
  print_int(unsigned(r3)); print_int(if w3 then 1 else 0);
  let (r4, w4) = alu_op(3, 0xff0f : bits(16), 0x0fff : bits(16));
  print_int(unsigned(r4)); print_int(if w4 then 1 else 0)
}

// EXPECT:
// 48
// 1
// 32
// 1
// 0
// 0
// 3855
// 1
