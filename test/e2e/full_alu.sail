// Mini sail-x86 ALU with all eight ops dispatched via an enum.
// The closest faithful integration test for sail-x86's
// alu_compute helper that the test suite has yet. Combines:
//
//  - enum-dispatched match
//  - polymorphic bits('n) operands
//  - tuple return (bits('n), bool)
//  - wildcard \`_\` patterns in tuple destructuring
//  - several ALU operations including modular wrap (CMP)

default Order dec

$include <prelude.sail>
enum ALUOp = {
  OP_ADD, OP_OR, OP_ADC, OP_SBB, OP_AND, OP_SUB, OP_XOR, OP_CMP
}

val do_op : forall 'n. (ALUOp, bits('n), bits('n)) -> (bits('n), bool)
function do_op(op, a, b) =
  match op {
    OP_ADD => (a + b, true),
    OP_OR  => (a | b, true),
    OP_ADC => (a + b, true),
    OP_SBB => (a - b, true),
    OP_AND => (a & b, true),
    OP_SUB => (a - b, true),
    OP_XOR => (a ^ b, true),
    OP_CMP => (a - b, false)
  }

val main : unit -> unit

function main() = {
  let (r1, _) = do_op(OP_ADD, 0x10 : bits(8), 0x20 : bits(8));
  print_int(unsigned(r1));
  let (r2, _) = do_op(OP_OR, 0xf0 : bits(8), 0x0f : bits(8));
  print_int(unsigned(r2));
  let (r3, _) = do_op(OP_AND, 0xff : bits(8), 0x0f : bits(8));
  print_int(unsigned(r3));
  let (r4, _) = do_op(OP_XOR, 0xff : bits(8), 0x55 : bits(8));
  print_int(unsigned(r4));
  let (r5, w5) = do_op(OP_CMP, 0x10 : bits(8), 0x20 : bits(8));
  print_int(unsigned(r5));
  print_int(if w5 then 1 else 0)
}

// EXPECT:
// 48
// 255
// 15
// 170
// 240
// 0
