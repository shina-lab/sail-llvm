// Six-way overload set covering int, bits(8/16/32), string,
// and bool. Each call site picks a different alternative based
// on the first arg's type. Stresses the overload-set lookup
// and the dispatch-by-first-arg-type heuristic.

default Order dec

$include <prelude.sail>
function show_int(n : int) -> string  = "int "  ^ dec_str(n)
function show_b8(b : bits(8)) -> string  = "b8 "  ^ hex_str(unsigned(b))
function show_b16(b : bits(16)) -> string = "b16 " ^ hex_str(unsigned(b))
function show_b32(b : bits(32)) -> string = "b32 " ^ hex_str(unsigned(b))
function show_str(s : string) -> string  = "str " ^ s
function show_bool(b : bool) -> string   = if b then "bool true" else "bool false"

overload show = {show_int, show_b8, show_b16, show_b32, show_str, show_bool}

val main : unit -> unit

function main() = {
  print_endline(show(42));
  print_endline(show(0xff : bits(8)));
  print_endline(show(0xabcd : bits(16)));
  print_endline(show(0xdeadbeef : bits(32)));
  print_endline(show("hello"));
  print_endline(show(true))
}

// EXPECT:
// int 42
// b8 0xff
// b16 0xabcd
// b32 0xdeadbeef
// str hello
// bool true
