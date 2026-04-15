// Regression: matching a union variant with a literal payload arm
// (e.g. `Word("hello")` or `Num(0)`) used to segfault when the
// scrutinee was a *different* variant. The cause: test_pattern
// computed `tag_match AND sub_pattern_test`, but the sub_pattern
// test ran emit_union_get_field at the matched variant's tag
// unconditionally, so a different-variant scrutinee yielded a
// garbage payload value. For string-payload variants the garbage
// looked like a pointer that downstream sail_string_eq derefenced.
//
// The fix wraps the sub-pattern tests in a CFG diamond guarded on
// the tag check, so the garbage value never feeds into a downstream
// test.

default Order dec

$include <prelude.sail>
union token = {
  Word : string,
  Num : int,
  Op : string
}

function describe(t : token) -> string = match t {
  Word("hello") => "greeting",
  Word(_)       => "other word",
  Num(0)        => "zero",
  Num(_)        => "number",
  Op("+") | Op("-") => "additive",
  Op(_)         => "other op"
}

val main : unit -> unit

function main() = {
  // The Word("hello") literal arm runs sail_string_eq on the
  // payload. Pre-fix, every non-Word call below crashed because
  // the literal-arm test extracted a "string" out of e.g. a Num
  // payload and called sail_string_eq on garbage.
  print_endline(describe(Word("hello")));
  print_endline(describe(Word("foo")));
  print_endline(describe(Num(0)));
  print_endline(describe(Num(7)));
  print_endline(describe(Op("+")));
  print_endline(describe(Op("-")));
  print_endline(describe(Op("*")))
}

// EXPECT:
// greeting
// other word
// zero
// number
// additive
// additive
// other op
