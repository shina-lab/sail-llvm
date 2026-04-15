// Scattered enum grown via `enum clause` decls. Same shape as
// scattered union: a forward `scattered enum X` declaration plus
// individual `enum clause X = Variant` decls that the sema
// register pass appends to a single EnumInfo.

default Order dec

$include <prelude.sail>
scattered enum Color
enum clause Color = Red
enum clause Color = Green
enum clause Color = Blue

scattered enum Mode
enum clause Mode = Lo
enum clause Mode = Hi

function rgb(c : Color) -> int = match c {
  Red   => 100,
  Green => 200,
  Blue  => 300
}

function flip(m : Mode) -> int = match m {
  Lo => 0,
  Hi => 1
}

val main : unit -> unit

function main() = {
  print_int(rgb(Red));
  print_int(rgb(Green));
  print_int(rgb(Blue));
  print_int(flip(Lo));
  print_int(flip(Hi))
}

// EXPECT:
// 100
// 200
// 300
// 0
// 1
