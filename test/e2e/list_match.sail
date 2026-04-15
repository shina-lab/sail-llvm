// List match patterns and the `::` cons operator. With the runtime
// helpers from the previous list commit, this is the natural way
// real Sail code consumes lists — recursive functions that pattern
// match Cons(h, t) and Nil().

default Order dec

$include <prelude.sail>
// Sum a list via match. Replaces the if/is_empty form from
// test/e2e/list.sail with idiomatic destructuring.
function sum(xs : list(int)) -> int =
  match xs {
    Nil()      => 0,
    Cons(h, t) => h + sum(t)
  }

// Find the maximum element. Demonstrates a multi-arm match where
// one arm uses the bound h and t and the other returns a default.
function max_or(xs : list(int), def : int) -> int =
  match xs {
    Nil()      => def,
    Cons(h, t) => {
      let rest : int = max_or(t, h);
      if h > rest then h else rest
    }
  }

// Length via match.
function len(xs : list(int)) -> int =
  match xs {
    Nil()      => 0,
    Cons(_, t) => 1 + len(t)
  }

// Membership: walks the list looking for n.
function contains(xs : list(int), n : int) -> bool =
  match xs {
    Nil()      => false,
    Cons(h, t) => if h == n then true else contains(t, n)
  }

val main : unit -> unit

function main() = {
  // Build via the cons operator. Right-associative so this parses
  // as 3 :: (1 :: (4 :: (1 :: (5 :: (9 :: (2 :: (6 :: Nil()))))))).
  let xs : list(int) = 3 :: 1 :: 4 :: 1 :: 5 :: 9 :: 2 :: 6 :: Nil();
  print_int(len(xs));            // 8
  print_int(sum(xs));            // 31
  print_int(max_or(xs, -1));     // 9
  print_int(if contains(xs, 5) then 1 else 0);  // 1
  print_int(if contains(xs, 7) then 1 else 0);  // 0
  // Empty-list edge cases.
  let ys : list(int) = Nil();
  print_int(len(ys));            // 0
  print_int(sum(ys));            // 0
  print_int(max_or(ys, 42))      // 42
}

// EXPECT:
// 8
// 31
// 9
// 1
// 0
// 0
// 0
// 42
