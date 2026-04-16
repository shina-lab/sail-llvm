// Regression from sail-x86 DOS boot: a real-mode near CALL rel16 must
// wrap the resulting IP to 16 bits. SeaBIOS executes:
//   E8 37 6C   call 0x13b0
// from return address 0xa779, so the wrapped target is 0x13b0, not
// 0x113b0.

default Order dec

$include <prelude.sail>
type word = bits(16)
type qword = bits(64)

struct Prefixes = {
  rex_w : bool,
  has_opsize : bool,
}

register decode_pos : int = 0
register next_rip : option(qword) = None()
register stack_top : word = 0x0000

val sign_extend2 : forall 'm 'n, 'm >= 'n. (int('m), bits('n)) -> bits('m)
function sign_extend2(m, v) = sail_sign_extend(v, m)

val zero_extend2 : forall 'm 'n, 'm >= 'n. (int('m), bits('n)) -> bits('m)
function zero_extend2(m, v) = sail_zero_extend(v, m)

val fetch2 : unit -> bits(16)
function fetch2() = {
  decode_pos = decode_pos + 2;
  0x6c37
}

val opsize_rel : Prefixes -> {16, 32}
function opsize_rel(pfx) =
  if pfx.rex_w then 32 else if pfx.has_opsize then 16 else 32

val opsize_forced64 : Prefixes -> {16, 32, 64}
function opsize_forced64(pfx) =
  if pfx.rex_w then 64 else if pfx.has_opsize then 16 else 32

val push : forall 'n, 'n > 0. (implicit('n), bits('n)) -> unit
function push(n, v) = if n == 16 then stack_top = v else ()

val main : unit -> unit

function main() = {
  let pfx : Prefixes = struct { rex_w = false, has_opsize = true };
  let return_addr : qword = 0x000000000000A779;
  let rs = opsize_rel(pfx);
  let offset : qword =
    if rs == 16 then sign_extend2(64, fetch2()) else sign_extend2(64, 0x00000000);
  let os = opsize_forced64(pfx);

  match os {
    16 => push(16, return_addr[15..0]),
    32 => (),
    64 => (),
  };

  next_rip = Some(zero_extend2(64, (return_addr + offset)[(os - 1) .. 0]));

  print_endline(hex_str(unsigned(stack_top)));
  match next_rip {
    Some(x) => print_endline(hex_str(unsigned(x))),
    None() => print_endline("none")
  }
}

// EXPECT:
// 0xa779
// 0x13b0
