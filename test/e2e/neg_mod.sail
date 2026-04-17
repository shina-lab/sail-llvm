// Integer `tdiv_int` / `tmod_int` with negative operands. These are
// the truncating-toward-zero variants defined in the Sail prelude
// (`arith.sail`). sailc's sema declares them as known builtins but
// no runtime impl was shipped — calls linked to undefined symbols.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // Sanity — positive operands.
  print_int(tdiv_int(10, 3));    // 3
  print_int(tmod_int(10, 3));    // 1

  // Negative dividend — tdiv truncates toward zero, tmod has the
  // sign of the dividend.
  print_int(tdiv_int(-7, 3));    // -2   (-7/3 rounded toward 0)
  print_int(tmod_int(-7, 3));    // -1   (-7 - (-2)*3)

  // Negative divisor.
  print_int(tdiv_int(7, -3));    // -2
  print_int(tmod_int(7, -3));    // 1

  // Both negative.
  print_int(tdiv_int(-7, -3));   // 2
  print_int(tmod_int(-7, -3))    // -1
}

// EXPECT:
// 3
// 1
// -2
// -1
// -2
// 1
// 2
// -1
