// Bug from sail-x86's modrm_rm: a may_throw function whose
// body is `if cond then throwing_call() else { ... }` returned
// undef from the success path of the call. The if-then-arm's
// lowering didn't store the call's extracted value into the
// merge slot, so the function-level wrap saw kInvalidValue and
// emitted ret undef.

default Order dec

$include <prelude.sail>
union exn = { Bad : int }

struct Reg = { idx : int, has_rex : bool }

union Op = { OpA : Reg, OpB : int }

val maybe_throw : int -> Op
function maybe_throw(x) = {
  if x < 0 then throw(Bad(x));
  OpA(struct { idx = x * 2, has_rex = false })
}

val pick : (bool, int) -> Op
function pick(use_throw, x) = {
  if use_throw then maybe_throw(x)
  else OpB(x + 100)
}

function unwrap(o : Op) -> int =
  match o {
    OpA(r) => r.idx,
    OpB(v) => v,
  }

val main : unit -> unit

function main() = {
  print_int(unwrap(pick(false, 5)));   // OpB(105) -> 105
  print_int(unwrap(pick(true,  7)));   // OpA(14)  -> 14
  print_int(unwrap(pick(false, 0)));   // OpB(100) -> 100
  print_int(unwrap(pick(true,  9)))    // OpA(18)  -> 18
}

// EXPECT:
// 105
// 14
// 100
// 18
