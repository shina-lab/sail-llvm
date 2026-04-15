default Order dec

$include <prelude.sail>
union Event = {
  Tick : int,
  Pair : (int, int),
  Quit,
}

function classify(e : Event) -> int =
  match e {
    Tick(n) => n,
    Pair(a, b) => a + b,
    Quit => 0,
  }

val main : unit -> unit

function main() = {
  print_int(classify(Tick(42)));
  print_int(classify(Pair(10, 20)));
  print_int(classify(Quit))
}

// EXPECT:
// 42
// 30
// 0
