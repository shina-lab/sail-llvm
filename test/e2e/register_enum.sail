default Order dec

$include <prelude.sail>

enum Mode = { Low, High }
register mode : Mode = High
register ready : bool = true

val main : unit -> unit
function main() = {
  print_int(if ready then 1 else 0);
  mode = match mode { Low => High, High => Low }
}

// EXPECT:
// 1
