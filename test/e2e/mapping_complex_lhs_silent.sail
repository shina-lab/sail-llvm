// Mappings whose clause LHS uses non-pattern-shaped expressions
// (function calls combined with `^` string concat) can't be flipped
// into a backward FunDef by parse_mapping. At call sites that invoke
// the mapping in the backward direction, sema used to surface the
// type mismatch against the forward direction as a hard error.
//
// Record a `<->` declaration as a mapping-forward name in sema
// facts, and silence the arg-type check at call sites for those
// names. sir_build's own `_backwards` redirect handles lowering at
// SIR time when a body exists; when it doesn't, the call remains
// as an extern reference the linker sees.
//
// sail-riscv's `vtype_assembly` mapping hits this path — its LHS
// concatenates `sew_flag(sew) ^ maybe_lmul_flag(lmul) ^ ...`, which
// the parser keeps as pattern-shaped `string_append` Constructor
// chains but the forward Fn signature is still `string -> tuple`.
// Assembly-direction callers pass a bits tuple and sema used to
// flag the mismatch.

default Order dec

$include <prelude.sail>

val sew_flag : bits(3) -> string
function sew_flag(x) = "s"

val lmul_flag : bits(3) -> string
function lmul_flag(x) = "l"

val ta_flag : bits(1) -> string
function ta_flag(x) = "t"

val ma_flag : bits(1) -> string
function ma_flag(x) = "m"

// The complex LHS `sew_flag(...) ^ ...` isn't flippable, so
// parse_mapping skips the backward FunDef. Silencing the sema
// arg-type check lets call sites in the disassembly direction type-
// check.
mapping vtype_assembly : string <-> (bits(1), bits(1), bits(3), bits(3)) = {
  sew_flag(sew) ^ lmul_flag(lmul) ^ ta_flag(ta) ^ ma_flag(ma) <-> (ma, ta, sew, lmul)
}

val emit_vtype : (bits(1), bits(1), bits(3), bits(3)) -> unit
function emit_vtype(ma, ta, sew, lmul) = {
  // Call into the backward direction via the forward name. Without
  // the silence rule this flagged
  //   "argument has type bits(1) but parameter expects string".
  print_endline(vtype_assembly(ma, ta, sew, lmul))
}

val main : unit -> unit

function main() = {
  emit_vtype(0b0, 0b0, 0b000, 0b000)
}

// EXPECT:
// sltm
