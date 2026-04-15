// Mini x86 instruction decoder. Decodes a (prefix, opcode,
// modrm_byte) triple into a human-readable string. Combines
// 9-arm match-on-bits, ModR/M bitfield extraction, conditional
// prefix handling, and multi-arg string concat — the cross-section
// of features sail-x86's instruction printer code uses.

default Order dec

$include <prelude.sail>
bitfield ModRM : bits(8) = {
  mod : 7..6, reg : 5..3, rm : 2..0
}

function get_op_name(opcode : bits(8)) -> string =
  match opcode {
    0x00 => "ADD r/m8 r8",
    0x01 => "ADD r/m32 r32",
    0x29 => "SUB r/m32 r32",
    0x31 => "XOR r/m32 r32",
    0x39 => "CMP r/m32 r32",
    0x89 => "MOV r/m32 r32",
    0x8b => "MOV r32 r/m32",
    0xc3 => "RET",
    0x90 => "NOP",
    _    => "?"
  }

function decode(prefix : bits(8), opcode : bits(8),
                modrm_byte : bits(8)) -> string = {
  let m = Mk_ModRM(modrm_byte);
  let m_str = " mod=" ^ dec_str(unsigned(m.mod))
            ^ " reg=" ^ dec_str(unsigned(m.reg))
            ^ " rm="  ^ dec_str(unsigned(m.rm));
  let pfx = if unsigned(prefix) == 0x66 then "66 " else "";
  pfx ^ get_op_name(opcode) ^ m_str
}

val main : unit -> unit

function main() = {
  print_endline(decode(0x00, 0x01, 0xc3));
  print_endline(decode(0x66, 0x29, 0xd0));
  print_endline(decode(0x00, 0x90, 0x00));
  print_endline(decode(0x00, 0xff, 0xff))
}

// EXPECT:
// ADD r/m32 r32 mod=3 reg=0 rm=3
// 66 SUB r/m32 r32 mod=3 reg=2 rm=0
// NOP mod=0 reg=0 rm=0
// ? mod=3 reg=7 rm=7
