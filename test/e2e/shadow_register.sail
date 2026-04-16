default Order dec
$include <prelude.sail>

register X : int

val main : unit -> unit
function main() = {
  X = 100;
  // Shadow register with local let
  {
    let X : int = 5;
    print_int(X)   // should print local 5
  };
  print_int(X);    // register still 100

  // Shadow a `var` with a `let` in a nested block
  var Y : int = 42;
  {
    let Y : int = 99;
    print_int(Y)   // 99 (local let shadows outer var)
  };
  print_int(Y)     // 42 (unchanged by the shadowed let)
}

// EXPECT:
// 5
// 100
// 99
// 42
