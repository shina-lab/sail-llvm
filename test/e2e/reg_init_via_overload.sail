default Order dec
$include <prelude.sail>

val mk_int : int -> int
function mk_int(n) = n * 10

val mk_bits : bits(8) -> int
function mk_bits(b) = unsigned(b)

overload mk = {mk_int, mk_bits}

register A : int = mk(5)             // mk_int -> 50
register B : int = mk(0xAB : bits(8)) // mk_bits -> 171

val main : unit -> unit
function main() = {
  print_int(A);    // 50
  print_int(B);    // 171
}

// EXPECT:
// 50
// 171
