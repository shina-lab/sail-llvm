// Calling a `mapping name : Lhs <-> Rhs` with the *forward* name
// but a value of type Rhs — i.e. `op(s)` where `s : Rhs`. Sail's
// type checker should recognize this as the backwards direction
// and resolve to the synthesised `<name>_backwards` companion.
//
// sail-riscv's prelude relies on this: e.g.
//   mapping bool_bit : bool <-> bit = { ... }
//   function bit_to_bool(x : bit) -> bool = bool_bit(x)
// The body calls `bool_bit` with a `bit` argument, matching the
// backward direction. Without the redirect, sema errors with
// "argument has type bits(1) but parameter expects bool".
//
// Fix: in sema's Call handling, when `<name>_backwards` exists and
// the call's arg types fit the backward direction better than the
// forward one, rewrite e->name to the backward symbol.

default Order dec

$include <prelude.sail>

mapping op : bits(2) <-> string = {
  0b00 <-> "ADD",
  0b01 <-> "SUB",
  0b10 <-> "MUL",
  0b11 <-> "DIV"
}

// Using the forward name with a string arg — sema should redirect
// to op_backwards under the hood.
function decode(s : string) -> unit = {
  let b : bits(2) = op(s);
  print_endline(hex_str(unsigned(b)))
}

// Using the forward name with a bits(2) arg — forward direction,
// no redirect.
function encode(b : bits(2)) -> unit = {
  print_endline(op(b))
}

// Multi-element forward LHS: `privLevel_bits : (bits(2), bit) <->
// Privilege`. Calling with a single `Privilege` arg must flip to
// the backward direction (1 param) rather than complaining that
// the forward wants 2 arguments.
enum Privilege = { User, Supervisor, Machine }

mapping priv_bits : (bits(2), bit) <-> Privilege = {
  (0b00, bitzero) <-> User,
  (0b01, bitzero) <-> Supervisor,
  (0b11, bitzero) <-> Machine,
}

function priv_to_str(p : Privilege) -> unit = {
  let (hi, _) = priv_bits(p);
  print_endline(hex_str(unsigned(hi)))
}

val main : unit -> unit

function main() = {
  decode("ADD");   // 0x0
  decode("DIV");   // 0x3
  encode(0b10);    // MUL
  priv_to_str(User);       // 0x0
  priv_to_str(Supervisor); // 0x1
  priv_to_str(Machine)     // 0x3
}

// EXPECT:
// 0x0
// 0x3
// MUL
// 0x0
// 0x1
// 0x3
