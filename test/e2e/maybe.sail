// Maybe-like option type via a Sail union with one int payload
// variant and one unit variant. safe_div returns NoVal on a
// zero divisor; get_or extracts the value or substitutes a
// default. The match's NoVal arm uses an explicit unit pattern.

default Order dec

$include <prelude.sail>
union Maybe = { JustVal : int, NoVal : unit }

function get_or(m : Maybe, def : int) -> int =
  match m {
    JustVal(v) => v,
    NoVal()    => def
  }

function safe_div(a : int, b : int) -> Maybe =
  if b == 0 then NoVal()
  else JustVal(a / b)

val main : unit -> unit

function main() = {
  print_int(get_or(safe_div(10, 2), -1));
  print_int(get_or(safe_div(10, 0), -1));
  print_int(get_or(safe_div(99, 3), 0))
}

// EXPECT:
// 5
// -1
// 33
