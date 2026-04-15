// Mini disassembler. Combines several features that have to all
// line up for sail-x86's instruction printer to work:
//   - match returning string
//   - string concatenation across multiple operands
//   - dec_str(unsigned(bits('n))) for register names

default Order dec

$include <prelude.sail>
function describe_op(op : bits(8), rd : bits(4), rs : bits(4)) -> string = {
  let mnemonic = match op {
    0x01 => "ADD",
    0x02 => "SUB",
    0x03 => "MUL",
    0x04 => "DIV",
    _    => "?"
  };
  mnemonic ^ " r" ^ dec_str(unsigned(rd)) ^ ", r" ^ dec_str(unsigned(rs))
}

val main : unit -> unit

function main() = {
  print_endline(describe_op(0x01, 0x3, 0x5));
  print_endline(describe_op(0x02, 0xa, 0xb));
  print_endline(describe_op(0x03, 0x0, 0xf));
  print_endline(describe_op(0xff, 0x0, 0x1))
}

// EXPECT:
// ADD r3, r5
// SUB r10, r11
// MUL r0, r15
// ? r0, r1
