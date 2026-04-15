// Scattered union grown via `union clause` decls, driven by a
// `function clause` decoder over concat patterns. This is the
// canonical shape of real ISA specs: the AST type, each variant's
// payload, and the decoder rule that builds it are all co-located
// one instruction at a time.

default Order dec

$include <prelude.sail>
// Forward-declare the AST type. Individual variants are added via
// `union clause` below.
scattered union ast

union clause ast = NOP : unit
union clause ast = ADD : (bits(3), bits(3), bits(3))  // rd, rs1, rs2
union clause ast = LDI : (bits(3), bits(7))           // rd, imm
union clause ast = ILL : unit

end ast

// Forward-declare the decoder; clauses follow.
scattered function decode : bits(16) -> ast

function clause decode(0b0000000000000000) = NOP()

function clause decode(0b001 @ rd : bits(3) @ rs1 : bits(3) @ rs2 : bits(3) @ 0b0000) =
  ADD(rd, rs1, rs2)

function clause decode(0b010 @ rd : bits(3) @ imm : bits(7) @ 0b000) =
  LDI(rd, imm)

function clause decode(_) = ILL()

end decode

// Classify each decoded instruction by tag so the test output is a
// plain integer we can read without print_ast support.
function tag_of(a : ast) -> int =
  match a {
    NOP()          => 0,
    ADD(_, _, _)   => 1,
    LDI(_, _)      => 2,
    ILL()          => 3
  }

// Pull out a field we can read back, to confirm the concat pattern
// bound the right slices.
function rd_of(a : ast) -> int =
  match a {
    ADD(rd, _, _) => unsigned(rd),
    LDI(rd, _)    => unsigned(rd),
    _             => -1
  }

function imm_of(a : ast) -> int =
  match a {
    LDI(_, imm) => unsigned(imm),
    _           => -1
  }

val main : unit -> unit

function main() = {
  // NOP literal
  let i0 : ast = decode(0b0000000000000000);
  print_int(tag_of(i0));                  // 0
  // ADD rd=5 rs1=2 rs2=7 => 0b001 101 010 111 0000 = 0x3570
  let i1 : ast = decode(0x3570);
  print_int(tag_of(i1));                  // 1
  print_int(rd_of(i1));                   // 5
  // LDI rd=3 imm=42 (0b0101010) => 0b010 011 0101010 000 = 0x4D50
  let i2 : ast = decode(0x4D50);
  print_int(tag_of(i2));                  // 2
  print_int(rd_of(i2));                   // 3
  print_int(imm_of(i2));                  // 42
  // Unknown
  let i3 : ast = decode(0xFFFF);
  print_int(tag_of(i3))                   // 3
}

// EXPECT:
// 0
// 1
// 5
// 2
// 3
// 42
// 3
