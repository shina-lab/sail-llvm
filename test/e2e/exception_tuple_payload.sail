default Order dec
$include <prelude.sail>

union exception = {
  Err2 : (int, int)
}

val risky : int -> int
function risky(n) = {
  if n > 100 then throw(Err2((n, n * 2)));
  n
}

val main : unit -> unit
function main() = {
  try {
    let r = risky(200);
    print_int(r)
  } catch {
    Err2((a, b)) => {
      print_int(a);
      print_int(b)
    }
  }
}

// EXPECT:
// 200
// 400
