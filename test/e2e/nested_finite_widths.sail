// Two successive finite choices determine the number of vector lanes.
// The second choice must be evaluated once and reach the outer call

// before the result of the inner call is widened to a common type.

default Order dec
$include <prelude.sail>
overload operator / = {tdiv_int}

register reads : int

function choose_elem(wide : bool) -> {8, 16} =
  if wide then 16 else 8

function choose_vector(wide : bool) -> {16, 32} = {
  reads = reads + 1;
  if wide then 32 else 16
}

val vector_bits : forall 'n, 'n in {16, 32}. int('n) -> bits('n)
function vector_bits(n) = sail_zeros(n)

val lanes : forall 'n 'e, 'n in {16, 32} & 'e in {8, 16}.
  (int('e), bits('n)) -> int
function lanes(e, x) = 'n / e

function count(wide_elem : bool, wide_vector : bool) -> int = {
  let e = choose_elem(wide_elem);
  let n = choose_vector(wide_vector);
  lanes(e, vector_bits(n))
}

val main : unit -> unit
function main() = {
  reads = 0;
  print_int(count(false, false));
  print_int(count(true, false));
  print_int(count(false, true));
  print_int(count(true, true));
  print_int(reads)
}

// EXPECT:
// 2
// 1
// 4
// 2
// 4
