default Order dec

$include <prelude.sail>
register counter : int
register flag : bool

function tick() -> int = {
  counter = counter + 1;
  counter
}

val main : unit -> unit

function main() = {
  counter = 0;
  flag = true;
  print_int(tick());
  print_int(tick());
  print_int(tick())
}

// EXPECT:
// 1
// 2
// 3
